from pathlib import Path
from datetime import datetime, timezone
import hashlib
import json
import re


root = Path(__file__).resolve().parent.parent
files = sorted([root / "artemis.c", root / "php_artemis.h",
                *root.glob("src/*.c"), *root.glob("src/*.h")])
digest = hashlib.sha256()
for file in files:
    digest.update(file.read_bytes())
source_hash = digest.hexdigest()
version = re.search(r'#define PHP_ARTEMIS_VERSION "([^"]+)"',
                    (root / "php_artemis.h").read_text(encoding="utf-8")).group(1)
unique = len(list((root / "tests").glob("*.phpt")))
base = root / ".codex/results"
branches = ["7.4", "8.0", "8.1", "8.2", "8.3", "8.4", "8.5"]
expected = {(platform, mode, branch)
            for platform, modes in [("linux", ["release", "debug"]), ("windows", ["release"])]
            for mode in modes for branch in branches}
expected.update(("linux", mode, branch)
                for mode in ["debug-zts", "valgrind"] for branch in ["7.4", "8.5"])
expected.update({("linux", "asan-ubsan", "8.3"), ("linux", "ubsan", "8.3"),
                 ("linux", "proton-0.40", "8.5")})
records = {}
paths = sorted([*(base / "upgrade").glob("*/*/metadata.txt"),
                *(base / "windows").glob("*/*/metadata.txt")])
for file in paths:
    metadata = dict(line.split("=", 1) for line in file.read_text(encoding="utf-8-sig").splitlines() if "=" in line)
    if metadata.get("SOURCE_SHA256") != source_hash or metadata.get("ARTEMIS_VERSION") != version:
        continue
    log = file.with_name("phpt.log")
    if not log.exists():
        continue
    text = re.sub(r"\x1b\[[0-9;]*m", "", log.read_text(encoding="utf-8", errors="replace"))
    total = re.search(r"Number of tests\s*:\s*(\d+)", text)
    counts = {name: re.search(r"Tests " + name + r"\s*:\s*(\d+)", text)
              for name in ["passed", "skipped", "failed", "warned", "leaked"]}
    if not total or not all(counts[name] for name in ["passed", "skipped", "failed", "warned"]):
        continue
    directory = file.parent
    platform = "windows" if "windows" in file.relative_to(base).parts else "linux"
    branch = ".".join(metadata["PHP_VERSION"].split(".")[:2])
    if "valgrind" in directory.name:
        mode = "valgrind"
    elif "asan-ubsan" in directory.name:
        mode = "asan-ubsan"
    elif "ubsan" in directory.name:
        mode = "ubsan"
    elif metadata["PHP_ZTS"] == "1":
        mode = "debug-zts"
    elif platform == "linux" and metadata["PROTON_VERSION"] == "0.40.0":
        mode = "proton-0.40"
    else:
        mode = "debug" if metadata["PHP_DEBUG"] == "1" else "release"
    key = (platform, mode, branch)
    if key not in expected:
        continue
    record = {"path": directory.relative_to(base).as_posix(), "platform": platform,
              "mode": mode, "branch": branch, "metadata": metadata,
              "tests": int(total.group(1)),
              **{name: int(value.group(1)) if value else 0 for name, value in counts.items()}}
    records[key] = (record, directory, text)

missing = sorted(expected - records.keys())
if missing:
    raise SystemExit("Missing current-source configurations: " + repr(missing))
for key, (record, directory, text) in records.items():
    if record["tests"] != unique or any(record[name] for name in ["failed", "warned", "leaked"]):
        raise SystemExit("Invalid PHPT result: " + record["path"])
    branch = tuple(map(int, record["branch"].split(".")))
    expected_skips = {"006_named_arguments.phpt"} if branch == (7, 4) else set()
    if branch >= (8, 2):
        expected_skips.update({"108_gc.phpt", "119_gc_pending.phpt"})
    skips = {re.split(r"[/\\]", item)[-1]
             for item in re.findall(r"^SKIP[^\r\n]*\[([^\]]+\.phpt)\]", text, re.MULTILINE)}
    if skips != expected_skips or record["skipped"] != len(expected_skips):
        raise SystemExit("Unexpected SKIP: " + record["path"])
    if "Stub/native API matched" not in (directory / "api.txt").read_text(encoding="utf-8-sig"):
        raise SystemExit("Missing API proof: " + record["path"])
    if record["mode"] == "valgrind" and not re.search(r"Tests leaked\s*:\s*0\b", text):
        raise SystemExit("Missing Valgrind proof: " + record["path"])
    if record["mode"] in ["asan-ubsan", "ubsan"]:
        symbols = (directory / "sanitizer-symbols.txt").read_text(encoding="utf-8")
        if "__ubsan_" not in symbols:
            raise SystemExit("Missing UBSan symbols: " + record["path"])
        if record["mode"] == "asan-ubsan" and ("__asan_" not in symbols or "libasan" not in
                (directory / "php-libraries.txt").read_text(encoding="utf-8")):
            raise SystemExit("Missing ASan proof: " + record["path"])

ordered = [records[key][0] for key in sorted(records)]
result = {"generatedAt": datetime.now(timezone.utc).isoformat(), "version": version,
          "sourceSha256": source_hash, "uniquePhptScenarios": unique,
          "configurations": len(ordered),
          "totals": {name: sum(record[name] for record in ordered)
                     for name in ["tests", "passed", "skipped", "failed", "warned", "leaked"]},
          "records": ordered}
output = root / "tests/results" / (version + ".json")
output.write_text(json.dumps(result, ensure_ascii=False, indent=4) + "\n", encoding="utf-8")
print(json.dumps({"sourceSha256": source_hash, "configurations": len(ordered),
                  "totals": result["totals"], "output": output.as_posix()}, ensure_ascii=False))
