import hashlib
import json
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
base = root / '.codex/results/d13'
sources = sorted([root / 'artemis.c', root / 'php_artemis.h', *root.glob('src/*.c'), *root.glob('src/*.h')])
source = hashlib.sha256(b''.join(p.read_bytes() for p in sources)).hexdigest()
test_hash = hashlib.sha256()
for path in sorted((p for p in (root / 'tests').rglob('*') if p.is_file() and p.suffix.lower() in ('.phpt', '.inc', '.php', '.c', '.h')), key=lambda p: p.relative_to(root / 'tests').as_posix()):
    test_hash.update(path.relative_to(root / 'tests').as_posix().encode() + b'\0')
    test_hash.update(path.read_bytes())
    test_hash.update(b'\0')
tests = test_hash.hexdigest()
stub = hashlib.sha256((root / 'artemis.stub.php').read_bytes()).hexdigest()
expected_count = len(list((root / 'tests').glob('*.phpt')))


def artifact(path):
    return {'path': path.relative_to(root).as_posix(), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}


def metadata(path):
    values = dict(line.split('=', 1) for line in path.read_text(encoding='utf-8-sig').splitlines() if '=' in line)
    for key, expected in [('SOURCE_SHA256', source), ('TEST_SHA256', tests), ('STUB_SHA256', stub)]:
        if values.get(key) != expected:
            raise RuntimeError(f'{key} mismatch: {path}')
    return values


def clean_log(path):
    return re.sub(r'\x1b\[[0-9;]*m', '', path.read_text(encoding='utf-8-sig'))


def run(name, directory, debug, zts):
    meta = metadata(directory / 'metadata.txt')
    if meta['PHP_DEBUG'] != str(debug) or meta['PHP_ZTS'] != str(zts):
        raise RuntimeError(f'Wrong actual build mode: {directory}')
    log_path = directory / 'phpt.log'
    log = clean_log(log_path)
    counts = {}
    for key in ('passed', 'skipped', 'failed', 'warned'):
        match = re.search(r'Tests ' + key + r'\s*:\s*(\d+)', log)
        if not match:
            raise RuntimeError(f'Incomplete PHPT: {directory}')
        counts[key] = int(match[1])
    if counts['failed'] or counts['warned'] or re.search(r'Tests leaked\s*:\s*[1-9]', log):
        raise RuntimeError(f'Failed PHPT: {directory}')
    if counts['passed'] + counts['skipped'] != expected_count or not re.search(r'^PASS .*122_broker_matrix\.phpt', log, re.M):
        raise RuntimeError(f'Mandatory broker PHPT missing: {directory}')
    branch = tuple(map(int, meta['PHP_VERSION'].split('.')[:2]))
    allowed = {'006_named_arguments.phpt'} if branch < (8, 0) else {'108_gc.phpt', '119_gc_pending.phpt'} if branch >= (8, 2) else set()
    skipped = re.findall(r'^SKIP[^\r\n]*[\\/]([^\\/\]]+\.phpt)\][^\r\n]*', log, re.M)
    if set(skipped) != allowed or len(skipped) != counts['skipped']:
        raise RuntimeError(f'Unexpected skips: {directory}')
    if 'valgrind' in name and not re.search(r'Tests leaked\s*:\s*0\b', log):
        raise RuntimeError('Valgrind summary missing')
    if 'Stub/native API matched' not in (directory / 'api.txt').read_text(encoding='utf-8-sig'):
        raise RuntimeError(f'API mismatch: {directory}')
    build_path = directory / 'build.log'
    if not build_path.exists():
        raise RuntimeError(f'Build evidence missing: {directory}')
    build = build_path.read_text(encoding='utf-8-sig', errors='replace')
    if re.search(r'warning C\d+|\.[ch]:\d+[^\n]*warning:|error C\d+|fatal error', build, re.I):
        raise RuntimeError(f'Compiler diagnostic: {directory}')
    item = {'name': name, 'metadata': meta, 'phpt': counts, 'skip_reasons': [line for line in log.splitlines() if line.startswith('SKIP ')],
            'log': artifact(log_path), 'build': artifact(build_path), 'broker_profiles': 7}
    if 'asan' in name or 'ubsan' in name:
        symbols = (directory / 'sanitizer-symbols.txt').read_text()
        if '__ubsan_' not in symbols or ('asan' in name and '__asan_' not in symbols):
            raise RuntimeError('Sanitizer instrumentation missing')
        if re.search(r'ERROR: (?:AddressSanitizer|LeakSanitizer)|runtime error:', log):
            raise RuntimeError('Sanitizer diagnostic')
        item['instrumentation'] = artifact(directory / 'sanitizer-symbols.txt')
    return item


runs = []
for version in ('74', '80', '81', '82', '83', '84', '85'):
    for mode in ('release', 'debug'):
        name = f'linux-{version}-{mode}'
        runs.append(run(name, base / name, int(mode == 'debug'), 0))
for name, zts in [('linux-74-zts', 1), ('linux-85-zts', 1), ('linux-83-asan', 0), ('linux-83-ubsan', 0),
                  ('linux-85-proton40', 0), ('linux-74-valgrind', 0), ('linux-85-valgrind', 0)]:
    runs.append(run(name, base / name, 1, zts))
for version in ('7.4.33', '8.0.30', '8.1.34', '8.2.34', '8.3.36', '8.4.26', '8.5.12'):
    chosen = None
    for candidate in sorted((root / '.codex/results/windows').glob(f'*/php-{version}-Release/metadata.txt'), reverse=True):
        if not (candidate.parent / 'report.txt').exists():
            continue
        try:
            metadata(candidate)
        except RuntimeError:
            continue
        chosen = candidate.parent
        break
    if chosen is None:
        raise RuntimeError(f'Windows evidence missing: {version}')
    runs.append(run(f'windows-{version}-release', chosen, 0, 0))

if '--matrix-only' in sys.argv:
    print(f'Validated full matrix: {len(runs)} configurations, {sum(item["phpt"]["passed"] for item in runs)} PASS')
    raise SystemExit(0)


def integration(name, directory, meta_name, log_name, expected):
    meta = metadata(directory / meta_name)
    log = clean_log(directory / log_name)
    if len(re.findall(r'^PASS ', log, re.M)) != expected or re.search(r'Fatal error|Warning:|FAIL|memory limit', log):
        raise RuntimeError(f'Incomplete integration: {name}')
    return {'name': name, 'metadata': meta, 'passed': expected, 'log': artifact(directory / log_name)}


integrations = [
    integration('management-roles-catalogs', base / 'management-final', 'management-metadata.txt', 'management.log', 3),
    integration('management-https', base / 'https', 'https-metadata.txt', 'https.log', 4),
    integration('management-disabled-amqp-independent', base / 'disabled', 'disabled-metadata.txt', 'disabled.log', 3),
    integration('independent-client-all-sections', base / 'sections', 'metadata.txt', 'sections.log', 11),
]
wire_captures = [artifact(path) for path in sorted((base / 'sections').glob('*.json'))]
if len(wire_captures) != 9:
    raise RuntimeError('Independent broker wire captures missing')
integrations[3]['wire_captures'] = wire_captures
for version in ('74', '80', '81', '82', '83', '84', '85'):
    integrations.append(integration('emulator-' + version, base / ('emulator-' + version), 'metadata.txt', 'brokers.log', 2))

tls = None
for directory in sorted((root / '.codex/results/tls').glob('*'), reverse=True):
    path = directory / 'roundtrip.log'
    if not path.exists():
        continue
    log = clean_log(path)
    if f'SOURCE_SHA256={source}' in log and f'TEST_SHA256={tests}' in log and 'Artemis TLS/mTLS/WSS: 4 round-trips, 8 rejected connections; passed' in log:
        tls = {'name': 'real-tls-mtls-wss', 'passed': 12, 'log': artifact(path)}
        break
if tls is None:
    raise RuntimeError('Current real TLS/WSS evidence missing')
integrations.append(tls)
fuzz_dir = base / 'fuzz-fixed'
fuzz = (fuzz_dir / 'fuzz.log').read_text()
if not re.fullmatch(r'iterations=100000 validated=[1-9]\d*\s*', fuzz):
    raise RuntimeError('Fuzz result incomplete')
manifest = dict((line.split('  ', 1)[1], line.split('  ', 1)[0]) for line in (fuzz_dir / 'sources.sha256').read_text().splitlines())
for path in sources:
    if manifest.get('/project/' + path.relative_to(root).as_posix()) != hashlib.sha256(path.read_bytes()).hexdigest():
        raise RuntimeError('Fuzz source mismatch')
brokers = json.loads((base / 'brokers.json').read_text(encoding='utf-8-sig'))
if set(brokers) != {'artemis', 'classic', 'qpid', 'rabbitmq', 'servicebus', 'sql'} or any('@sha256:' not in item['image'] for item in brokers.values()):
    raise RuntimeError('Pinned broker provenance incomplete')
report = {
    'date': '2026-12-06', 'step': 'Д13', 'status': 'complete', 'source_sha256': source, 'test_sha256': tests, 'stub_sha256': stub,
    'unique_phpt': expected_count, 'runs': runs, 'brokers': brokers, 'integration': integrations,
    'totals': {key: sum(item['phpt'][key] for item in runs) for key in ('passed', 'skipped', 'failed', 'warned')},
    'broker_profile_runs': sum(item['broker_profiles'] for item in runs),
    'fuzz': {'iterations': 100000, 'sanitizers': ['address', 'undefined'], 'log': artifact(fuzz_dir / 'fuzz.log'), 'manifest': artifact(fuzz_dir / 'sources.sha256')},
    'quality': {'actionlint': artifact(base / 'quality/actionlint.log'),
                'workflows': [artifact(root / '.github/workflows' / name) for name in ('verify.yml', 'windows.yml')]},
    'azure_cloud': 'Deferred to the last optional pre-release item by explicit user decision; local emulator results do not imply cloud acceptance',
    'notes': ['Final configurations have full clean PHPT runs, without merging selective retries',
              'Read timeout checks inspect stream metadata for both zero and negative read results before classifying a transport failure',
              'Remote AMQP values are round-tripped through the message typed model in PHPT 218',
              'RabbitMQ tmpfs ownership matches the pinned Alpine image UID/GID; Qpid test ACL explicitly grants anonymous AMQP and denies management',
              'SQL/emulator, management catalog and full PHP matrices are run as separate phases on the 8 GiB host',
              'ASan/UBSan use USE_ZEND_ALLOC=0 and ZEND_DONT_UNLOAD_MODULES=1; LeakSanitizer remains enabled',
              'An initial sanitizer run omitted the established module-retention setting and reported a 40-byte TLS allocation after DSO unload; the final full run retains DSOs and has no diagnostic',
              'Known limits for raw message-format, legacy getters, management provider scope and Azure are retained in the documentation']}
(root / 'tests/results/d13.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
print(f'Validated {len(runs)} configurations: {report["totals"]}; broker profiles={report["broker_profile_runs"]}; integrations={sum(item["passed"] for item in integrations)}; source={source}')
