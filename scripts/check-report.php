<?php
$log = file_get_contents($argv[1]);
$log = preg_replace('/\x1b\[[0-9;]*m/', '', $log);
foreach (['failed', 'warned'] as $name) {
    if (!preg_match('/Tests ' . $name . '\s*:\s*0\b/', $log)) {
        fwrite(STDERR, "Invalid PHPT summary: $name\n"); exit(1);
    }
}
if (preg_match('/Tests leaked\s*:\s*([1-9]\d*)/', $log)) { fwrite(STDERR, "Valgrind leaks\n"); exit(1); }
preg_match_all('/^SKIP[^\r\n]*\[([^\]]+\.phpt)\][^\r\n]*/m', str_replace("\r", "\n", $log), $skips);
foreach ($skips[1] as $file) {
    $name = basename($file);
    $allowed = ($name === '006_named_arguments.phpt' && PHP_VERSION_ID < 80000)
        || (in_array($name, ['108_gc.phpt', '119_gc_pending.phpt'], true) && PHP_VERSION_ID >= 80200)
        || (getenv('ARTEMIS_TEST_OFFLINE') === '1' && preg_match('/^1\d\d_/', $name));
    if ($name === '122_broker_matrix.phpt' && !getenv('ARTEMIS_BROKER_MATRIX')) $allowed = true;
    if (!$allowed) { fwrite(STDERR, "Unexpected SKIP: $name\n"); exit(1); }
}
$expected = count(glob($argv[2] . '/*.phpt'));
if (!preg_match('/Number of tests\s*:\s*(\d+)/', $log, $total) || (int) $total[1] !== $expected) {
    fwrite(STDERR, "Incomplete PHPT run\n"); exit(1);
}
if (preg_match('/Tests skipped\s*:\s*(\d+)/', $log, $count) && (int) $count[1] !== count($skips[1])) {
    fwrite(STDERR, "Unparsed SKIP records\n"); exit(1);
}
echo "Validated PHPT: $expected scenarios\n";
