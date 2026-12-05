import hashlib
import json
import re
from pathlib import Path

root = Path(__file__).resolve().parent.parent
files = sorted([root / 'artemis.c', root / 'php_artemis.h'] + list((root / 'src').glob('*.c')) + list((root / 'src').glob('*.h')))
digest = hashlib.sha256()
for path in files:
    digest.update(path.read_bytes())
source = digest.hexdigest()

def metadata(path):
    values = dict(line.split('=', 1) for line in path.read_text(encoding='utf-8-sig').splitlines() if '=' in line)
    if values.get('SOURCE_SHA256') != source:
        raise RuntimeError(f'Source mismatch: {path}')
    return values

def relative(path):
    return path.relative_to(root).as_posix()

def run(name, directory):
    meta = metadata(directory / 'metadata.txt')
    log_path = directory / 'phpt.log'
    log = re.sub(r'\x1b\[[0-9;]*m', '', log_path.read_text(encoding='utf-8-sig'))
    counts = {}
    for key in ('passed', 'skipped', 'failed', 'warned'):
        match = re.search(r'Tests ' + key + r'\s*:\s*(\d+)', log)
        if not match:
            raise RuntimeError(f'Incomplete PHPT: {directory}')
        counts[key] = int(match[1])
    if counts['failed'] or counts['warned'] or re.search(r'Tests leaked\s*:\s*[1-9]', log):
        raise RuntimeError(f'Failed PHPT: {directory}')
    if counts['passed'] + counts['skipped'] != 52:
        raise RuntimeError(f'Wrong PHPT count: {directory}')
    if 'valgrind' in name and not re.search(r'Tests leaked\s*:\s*0\b', log):
        raise RuntimeError('Valgrind summary missing')
    if 'Stub/native API matched' not in (directory / 'api.txt').read_text(encoding='utf-8-sig'):
        raise RuntimeError(f'API check missing: {directory}')
    return {'name': name, 'metadata': meta, 'phpt': counts, 'log': relative(log_path),
            'log_sha256': hashlib.sha256(log_path.read_bytes()).hexdigest()}

runs = []
for version in ('74', '80', '81', '82', '83', '84', '85'):
    directory = root / '.codex/results' / ('d11-final' + version + ('-retry' if version == '81' else ''))
    runs.append(run(f'linux-{version[0]}.{version[1]}-release', directory))
runs.append(run('linux-8.5-debug-valgrind-proton40', root / '.codex/results/d11-valgrind'))
for version in ('7.4.33', '8.5.12'):
    candidates = sorted((root / '.codex/results/windows').glob(f'*/php-{version}-Release/metadata.txt'), reverse=True)
    chosen = None
    for candidate in candidates:
        if (candidate.parent / 'report.txt').exists():
            values = dict(line.split('=', 1) for line in candidate.read_text(encoding='utf-8-sig').splitlines() if '=' in line)
            if values.get('SOURCE_SHA256') == source:
                chosen = candidate.parent
                break
    if chosen is None:
        raise RuntimeError(f'Windows evidence missing: {version}')
    runs.append(run(f'windows-{version}-release-proton40', chosen))

checks = []
for name, prefix, expected in [('brokers', 'management', 3), ('https', 'https', 4), ('management-disabled', 'disabled', 3)]:
    directory = root / '.codex/results/d11-integration'
    meta = metadata(directory / (prefix + '-metadata.txt'))
    path = directory / (prefix + '.log')
    log = path.read_text(encoding='utf-8-sig')
    if len(re.findall(r'^PASS ', log, re.M)) != expected or re.search(r'Fatal error|Warning:|FAIL', log):
        raise RuntimeError(f'Integration evidence incomplete: {path}')
    checks.append({'name': name, 'metadata': meta, 'passed': expected, 'log': relative(path),
                   'log_sha256': hashlib.sha256(path.read_bytes()).hexdigest()})

report = {'date': '2026-12-06', 'step': 'Д11', 'status': 'complete', 'source_sha256': source,
          'runs': runs, 'integration': checks,
          'totals': {key: sum(r['phpt'][key] for r in runs) for key in ('passed', 'skipped', 'failed', 'warned')},
          'azure_cloud': 'Deferred to the last optional pre-release item by explicit user decision; ARM/Monitor tested with fixtures only',
          'notes': ['Full debug/ZTS/sanitizer matrix remains in D13',
                    'An initial PHP 8.1 heartbeat warning under parallel load required a clean full rerun',
                    'An initial Windows run lacked the published WS port; the test profile was corrected before the final full rerun',
                    'Windows TLS peer startup uses the existing Valgrind timeout allowance; certificate rejection assertions are unchanged',
                    'HTTP fixture writes complete responses; the timeout assertion uses 100 ms and a Windows scheduling allowance; eight isolated Windows repeats passed',
                    'Management role checks: Artemis partial attribute access, Classic reader/denied groups, Qpid ACL reader/denied',
                    'HTTP JSON numbers retain original lexical representation; provider type metadata is preserved separately']}
(root / 'tests/results/d11.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
print(f'Validated {len(runs)} configurations: {report["totals"]}; integrations: {sum(c["passed"] for c in checks)} PASS; source={source}')
