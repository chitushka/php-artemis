<?php
require_once __DIR__ . '/bootstrap.inc';
function managementFixture(callable $test, string $tls = ''): void
{
    $args = [PHP_BINARY, '-n'];
    if ($extension = getenv('ARTEMIS_TEST_OPENSSL')) { $args[] = '-d'; $args[] = 'extension=' . $extension; }
    $args[] = __DIR__ . '/management-server.php'; $args[] = $tls;
    $pipes = [];
    $process = proc_open($args, [0 => ['pipe','r'], 1 => ['pipe','w'], 2 => ['pipe','w']], $pipes);
    check(is_resource($process));
    try {
        stream_set_timeout($pipes[1], 10);
        $port = (int) fgets($pipes[1]); check($port > 0);
        $test(($tls ? 'https' : 'http') . '://127.0.0.1:' . $port);
    } finally {
        proc_terminate($process); foreach ($pipes as $pipe) fclose($pipe); proc_close($process);
    }
}
function mfield(array $node, string $key): ?array
{
    foreach ($node['value'] as $pair) if ($pair[0] === $key) return $pair[1];
    return null;
}
function mvalue(array $result, string $key)
{
    return mfield($result['data'], $key)['value'];
}
