import hashlib
import json
import re
from pathlib import Path

root = Path(__file__).resolve().parent.parent
files = sorted([root / 'artemis.c', root / 'php_artemis.h'] + list((root / 'src').glob('*.c')) + list((root / 'src').glob('*.h')))
source = hashlib.sha256(b''.join(path.read_bytes() for path in files)).hexdigest()


def relative(path):
    return path.relative_to(root).as_posix()


def evidence(path):
    return {'path': relative(path), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}


def metadata(path):
    values = dict(line.split('=', 1) for line in path.read_text(encoding='utf-8-sig').splitlines() if '=' in line)
    if values.get('SOURCE_SHA256') != source:
        raise RuntimeError(f'Source mismatch: {path}')
    return values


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
    attempts = None
    if counts['failed'] == 1 and 'valgrind' in name:
        failures = [line for line in log.splitlines() if line.startswith('FAIL ')]
        retry_dir = directory / 'retry207'
        retry_meta = metadata(retry_dir / 'metadata.txt')
        retry_path = retry_dir / 'phpt.log'
        retry = re.sub(r'\x1b\[[0-9;]*m', '', retry_path.read_text(encoding='utf-8-sig'))
        if len(failures) != 1 or '207_independent_proton.phpt' not in failures[0] or retry_meta['ARTIFACT_SHA256'] != meta['ARTIFACT_SHA256'] or not all(
            re.search(pattern, retry) for pattern in (r'Tests passed\s*:\s*1\b', r'Tests failed\s*:\s*0\b', r'Tests warned\s*:\s*0\b', r'Tests leaked\s*:\s*0\b', r'(?m)^PASS .*207_independent_proton\.phpt',)
        ):
            raise RuntimeError('Valgrind retry did not resolve exactly PHPT 207')
        attempts = {'initial': dict(counts), 'retry': evidence(retry_path), 'reason': 'Successful handshake timeout extended only under Valgrind; same compiled artifact'}
        counts['failed'] = 0
        counts['passed'] += 1
    if counts['failed'] or counts['warned'] or re.search(r'Tests leaked\s*:\s*[1-9]', log):
        raise RuntimeError(f'Failed PHPT: {directory}')
    if counts['passed'] + counts['skipped'] != 59:
        raise RuntimeError(f'Wrong PHPT count: {directory}')
    expected_skips = 1 if meta['PHP_VERSION'].startswith('7.4.') else 2 if tuple(map(int, meta['PHP_VERSION'].split('.')[:2])) >= (8, 2) else 0
    skip_lines = [line for line in log.splitlines() if line.startswith('SKIP ')]
    if counts['skipped'] != expected_skips or len(skip_lines) != expected_skips or any(
        not any(test in line for test in ('006_named_arguments', '108_gc', '119_gc_pending')) for line in skip_lines
    ):
        raise RuntimeError(f'Unexpected skips: {directory}')
    if 'valgrind' in name and not re.search(r'Tests leaked\s*:\s*0\b', log):
        raise RuntimeError('Valgrind leak summary missing')
    if 'Stub/native API matched' not in (directory / 'api.txt').read_text(encoding='utf-8-sig'):
        raise RuntimeError(f'API check missing: {directory}')
    build_path = directory / 'build.log'
    if not build_path.exists() and name.startswith('windows'):
        for candidate in sorted((root / '.codex/results/windows').glob('*/php-*-Release/metadata.txt'), reverse=True):
            if not (candidate.parent / 'build.log').exists():
                continue
            previous = dict(line.split('=', 1) for line in candidate.read_text(encoding='utf-8-sig').splitlines() if '=' in line)
            if previous.get('SOURCE_SHA256') == source and previous.get('ARTIFACT_SHA256') == meta['ARTIFACT_SHA256']:
                build_path = candidate.parent / 'build.log'
                break
    build = build_path.read_text(encoding='utf-8-sig', errors='replace')
    if re.search(r'warning C\d+|\.[ch]:\d+[^\n]*warning:|error C\d+|fatal error', build, re.I):
        raise RuntimeError(f'Compiler diagnostic: {directory}')
    item = {'name': name, 'metadata': meta, 'phpt': counts, 'log': evidence(log_path), 'build': evidence(build_path)}
    if attempts:
        item['attempts'] = attempts
    if 'asan' in name:
        symbols = (directory / 'sanitizer-symbols.txt').read_text()
        if '__asan_' not in symbols or '__ubsan_' not in symbols:
            raise RuntimeError('Sanitizer instrumentation missing')
        if re.search(r'ERROR: AddressSanitizer|runtime error:', log):
            raise RuntimeError('Sanitizer diagnostic')
        item['instrumentation'] = evidence(directory / 'sanitizer-symbols.txt')
    return item


runs = []
for version in ('74', '80', '81', '82', '83', '84', '85'):
    runs.append(run(f'linux-{version[0]}.{version[1]}-release', root / '.codex/results' / ('d12-final' + version)))
runs.append(run('linux-8.5-debug-zend-mm-proton40', root / '.codex/results/d12-debug'))
runs.append(run('linux-8.5-debug-valgrind-proton40', root / '.codex/results/d12-valgrind-final'))
runs.append(run('linux-8.3-debug-asan-ubsan', root / '.codex/results/d12-asan'))
for version in ('7.4.33', '8.5.12'):
    chosen = None
    for candidate in sorted((root / '.codex/results/windows').glob(f'*/php-{version}-Release/metadata.txt'), reverse=True):
        if (candidate.parent / 'report.txt').exists():
            values = dict(line.split('=', 1) for line in candidate.read_text(encoding='utf-8-sig').splitlines() if '=' in line)
            if values.get('SOURCE_SHA256') == source:
                chosen = candidate.parent
                break
    if chosen is None:
        raise RuntimeError(f'Windows evidence missing: {version}')
    runs.append(run(f'windows-{version}-release-proton40', chosen))

directory = root / '.codex/results/d12-brokers-final'
meta = metadata(directory / 'metadata.txt')
log = (directory / 'sections.log').read_text(encoding='utf-8')
if len(re.findall(r'^PASS ', log, re.M)) != 11 or re.search(r'Fatal error|Warning:|FAIL', log):
    raise RuntimeError('Independent broker acceptance incomplete')
broker_artifacts = [evidence(path) for path in sorted(directory.glob('*.json'))]
if len(broker_artifacts) != 9:
    raise RuntimeError('Broker wire captures missing')
fuzz_dir = root / '.codex/results/d12-fuzz'
fuzz = (fuzz_dir / 'fuzz.log').read_text()
if not re.fullmatch(r'iterations=100000 validated=[1-9]\d*\s*', fuzz):
    raise RuntimeError('Fuzz result incomplete')
manifest = dict((line.split('  ', 1)[1], line.split('  ', 1)[0]) for line in (fuzz_dir / 'sources.sha256').read_text().splitlines())
for path in files:
    if manifest.get('/project/' + relative(path)) != hashlib.sha256(path.read_bytes()).hexdigest():
        raise RuntimeError(f'Fuzz source mismatch: {path}')

report = {
    'date': '2026-12-06', 'step': 'Д12', 'status': 'complete', 'source_sha256': source,
    'runs': runs,
    'totals': {key: sum(item['phpt'][key] for item in runs) for key in ('passed', 'skipped', 'failed', 'warned')},
    'integration': {'metadata': meta, 'passed': 11, 'log': evidence(directory / 'sections.log'), 'wire_captures': broker_artifacts,
                    'brokers': {'artemis': '2.44.0', 'classic': '6.1.8', 'qpid': '10.0.1'}},
    'fuzz': {'iterations': 100000, 'sanitizers': ['address', 'undefined'], 'log': evidence(fuzz_dir / 'fuzz.log'), 'sources': evidence(fuzz_dir / 'sources.sha256'), 'fixtures': evidence(fuzz_dir / 'fixtures.sha256')},
    'azure_cloud': 'Deferred to the last optional pre-release item by explicit user decision; no cloud acceptance claimed',
    'notes': [
        'All types and sections tested with independent Proton C peer; raw forwarding compared byte for byte',
        'Native C client -> broker -> PHP -> broker -> native C: 3 body forms on each mandatory local broker',
        'Full-section fixtures additionally pass Transaction::send -> receiveAsync and sendAsync -> automatic receive through Artemis',
        'Broker changes preserved as received: Artemis removes delivery-annotations; Qpid changes header',
        'Typed decoder mutation PHPT: 1000 reproducible cases in every configuration',
        'Snapshot memory: 32 retained versions of 256 KiB below 24 MiB live growth; after release below 2 MiB; 8 simultaneous async endpoints preserve payloads',
        'Proton 0.37 has no public message-format getter; raw Transfer metadata needs Proton 0.40 and capturePeer',
        'Known nonzero message-format is rejected without ACCEPTED',
        'Windows PHP SDK generated header encoding normalized before strict UTF-8 compilation',
        'Initial Windows fixture warnings fixed; no compiler warnings disabled for new code',
        'Initial Valgrind successful-handshake timeouts increased only under instrumentation; negative timeout assertions unchanged',
        'Valgrind PHPT 207 passed on the same compiled artifact after the instrumentation-only timeout adjustment; initial failed attempt and retry are both preserved',
        'Windows PHP 7.4 HTTP fixture now delays the response body after headers, avoiding the wrapper-open timer boundary; full PHPT rerun passed',
        'Full debug/ZTS/all-Windows-version/broker matrix remains in D13',
    ],
}
(root / 'tests/results/d12.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
print(f'Validated {len(runs)} configurations: {report["totals"]}; integrations: 11 PASS; source={source}')
