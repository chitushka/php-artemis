import json
import hashlib
import re
from pathlib import Path

root = Path(__file__).resolve().parent.parent
source_files = sorted([root / "artemis.c", root / "php_artemis.h"] + list((root / "src").glob("*.c")) + list((root / "src").glob("*.h")))
digest = hashlib.sha256()
for path in source_files:
    digest.update(path.read_bytes())
source_hash = digest.hexdigest()
if source_hash != "145f1b5a7fb11c8dbda01c93ddb65fa861bc9275446816981f6b6d4fbd394d2b":
    raise RuntimeError("Recorded broker evidence belongs to another C source; rerun broker scenarios before updating this snapshot")
runs = []
paths = [(f"{v}-release", root / ".codex/results/d9-matrix" / f"{v}-release")
         for v in ("7.4", "8.0", "8.1", "8.2", "8.3", "8.4", "8.5")]
paths.append(("8.3-debug", root / ".codex/results/d9-final"))
if (root / ".codex/results/d9-valgrind/phpt.log").exists():
    paths.append(("8.3-debug-valgrind", root / ".codex/results/d9-valgrind"))
for name, directory in paths:
    metadata = dict(line.split("=", 1) for line in (directory / "metadata.txt").read_text(encoding="utf-8").splitlines() if "=" in line)
    if metadata["SOURCE_SHA256"] != source_hash:
        raise RuntimeError(f"Source mismatch: {name}")
    log = re.sub(r"\x1b\[[0-9;]*m", "", (directory / "phpt.log").read_text(encoding="utf-8"))
    counts = {}
    for key in ("passed", "skipped", "failed", "warned"):
        match = re.search(r"Tests " + key + r"\s*:\s*(\d+)", log)
        if not match:
            raise RuntimeError(f"Incomplete PHPT: {name}")
        counts[key] = int(match[1])
    if counts["failed"] or counts["warned"] or re.search(r"Tests leaked\s*:\s*[1-9]", log):
        raise RuntimeError(f"Failed run: {name}")
    runs.append({"name": name, "metadata": metadata, "phpt": counts,
                 "log": str((directory / "phpt.log").relative_to(root)).replace("\\", "/")})
report = {
    "date": "2026-12-05", "step": "Д9", "status": "complete_local_azure_deferred",
    "azure_emulator": {"version": "1.1.2", "sql_edge": "2.0.0", "result": "PASS", "transport": "TCP", "sasl": "PLAIN", "scenarios": ["queue roundtrip/release/redelivery/accept", "topic/subscription roundtrip/release/redelivery/accept"], "cloud_acceptance": False},
    "source_sha256": source_hash, "runs": runs,
    "broker_scenarios": [
        {"broker": broker, "version": version, "transport": transport, "sasl": sasl,
         "result": "PASS", "scenarios": ["roundtrip", "properties", "release", "redelivery", "accept"]}
        for broker, version, transport, sasl in [
            ("Artemis", "2.44.0", "TLS", "PLAIN"),
            ("ActiveMQ Classic", "6.1.8", "TLS", "PLAIN"),
            ("Qpid Broker-J", "10.0.1", "TLS", "PLAIN"),
            ("RabbitMQ", "4.3", "TLS", "PLAIN"),
            ("ActiveMQ Classic", "6.1.8", "TCP", "ANONYMOUS"),
            ("Qpid Broker-J", "10.0.1", "TCP", "ANONYMOUS"),
            ("RabbitMQ", "4.3", "mTLS", "EXTERNAL"),
        ]
    ],
    "azure_cloud": {"result": "NOT_RUN", "reason": "Нет Azure subscription и авторизованного контекста", "required": ["TLS", "WSS", "SAS", "Entra ID", "CBS renewal", "queue", "topic/subscription", "lock expiry", "disconnect during settlement", "restricted roles", "wrong audience", "expired token"]},
    "additional_capabilities": {"transactions": "Не проверены на новых брокерах", "dynamic_nodes": "Не проверены на новых брокерах", "ws_wss": "Сохранены регрессии управляемого партнёра; Azure не проверен"},
    "notes": ["Первый прогон 7.4 при одновременном запуске SQL имел таймаут отправки; после остановки SQL полный повтор прошёл", "Windows и полная debug/ZTS/sanitizer-матрица Д13 в этот отчёт не включены"],
}
(root / "tests/results/d9.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(f"Validated {len(runs)} runs, {sum(r['phpt']['passed'] for r in runs)} PASS")
