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
    return dict(line.split('=', 1) for line in path.read_text(encoding='utf-8-sig').splitlines() if '=' in line)

def run(name, directory):
    meta = metadata(directory / 'metadata.txt')
    if meta['SOURCE_SHA256'] != source:
        raise RuntimeError(f'Source mismatch: {directory}')
    log = re.sub(r'\x1b\[[0-9;]*m', '', (directory / 'phpt.log').read_text(encoding='utf-8-sig'))
    counts = {}
    for key in ('passed', 'skipped', 'failed', 'warned'):
        match = re.search(r'Tests ' + key + r'\s*:\s*(\d+)', log)
        if not match:
            raise RuntimeError(f'Incomplete PHPT: {directory}')
        counts[key] = int(match[1])
    if counts['failed'] or counts['warned'] or re.search(r'Tests leaked\s*:\s*[1-9]', log):
        raise RuntimeError(f'Failed PHPT: {directory}')
    if counts['passed'] + counts['skipped'] != 49:
        raise RuntimeError(f'Wrong test count: {directory}')
    if 'valgrind' in name and not re.search(r'Tests leaked\s*:\s*0\b', log):
        raise RuntimeError('Valgrind summary missing')
    return {'name': name, 'metadata': meta, 'phpt': counts,
            'exact_wire_exercised': meta['PROTON_VERSION'] == '0.40.0',
            'log': str((directory / 'phpt.log').relative_to(root)).replace('\\', '/')}

runs = [run(f'linux-{v}-release', root / '.codex/results/d10-matrix' / f'{v}-release')
        for v in ('7.4', '8.0', '8.1', '8.2', '8.3', '8.4', '8.5')]
runs.append(run('linux-8.5-debug-valgrind-proton40', root / '.codex/results/d10-valgrind40'))
for version in ('7.4.33', '8.5.12'):
    candidates = sorted((root / '.codex/results/windows').glob(f'*/php-{version}-Release/metadata.txt'), reverse=True)
    chosen = next((p.parent for p in candidates if metadata(p).get('SOURCE_SHA256') == source and (p.parent / 'report.txt').exists()), None)
    if chosen is None:
        raise RuntimeError(f'Windows evidence missing: {version}')
    runs.append(run(f'windows-{version}-release-proton40', chosen))

tls = None
for path in sorted((root / '.codex/results/tls').glob('*/roundtrip.log'), reverse=True):
    log = path.read_text(encoding='utf-8-sig')
    if f'SOURCE_SHA256={source}' in log and '4 round-trips, 8 rejected connections; passed' in log:
        tls = {'result': 'PASS', 'roundtrips': 4, 'expected_certificate_rejections': 8,
               'transports': ['TLS', 'mTLS', 'WSS', 'mTLS/WSS'],
               'log': str(path.relative_to(root)).replace('\\', '/')}
        break
if tls is None:
    raise RuntimeError('TLS/WSS evidence missing')

report = {'date': '2026-12-05', 'step': 'Д10', 'status': 'complete', 'source_sha256': source,
          'runs': runs, 'tls_wss': tls,
          'totals': {key: sum(r['phpt'][key] for r in runs) for key in ('passed', 'skipped', 'failed', 'warned')},
          'capabilities': {'0.37.0': {'public_getters': True, 'incoming_raw': False},
                           '0.40.0': {'public_getters': True, 'incoming_raw': True}},
          'azure_cloud': 'Deferred to the last pre-release item by user decision',
          'notes': ['FRAME logger and RAW 0.37 cannot provide exact incoming fields',
                    'Timing-sensitive no-credit tests use 1500 ms under Valgrind; normal limits unchanged',
                    'Full debug/ZTS/sanitizer matrix remains in D13']}
if source != 'fc6c9039fe6fa820605c99226374b1f95f666e556f52b214bac28e8eb41c1844':
    raise RuntimeError('Recorded broker evidence belongs to another source; repeat broker checks before updating this snapshot')
report['broker_checks'] = {
    'source_sha256': source, 'php': '8.5.12', 'proton': '0.40.0',
    'artifact_sha256': '465735d9037c082faa97b084c8cdb13fd9d1cabc5afb857aea49abc9ce5dabb0',
    'result': 'PASS', 'checks': ['Open', 'Begin', 'Attach', 'roundtrip', 'release', 'redelivery', 'accept'],
    'profiles': ['Artemis 2.44.0 PLAIN/TLS', 'Classic 6.1.8 PLAIN/TLS',
                 'Qpid Broker-J 10.0.1 PLAIN/TLS', 'RabbitMQ 4.3 PLAIN/TLS',
                 'Classic 6.1.8 ANONYMOUS/TCP', 'Qpid Broker-J 10.0.1 ANONYMOUS/TCP',
                 'RabbitMQ 4.3 EXTERNAL/mTLS']}
(root / 'tests/results/d10.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
print(f'Validated {len(runs)} configurations: {report["totals"]}')
