<?php
require_once __DIR__ . '/bootstrap.inc';
function withPeer(string $mode, callable $test): void
{
    $program = getenv('ARTEMIS_PEER_PROGRAM');
    $pipes = [];
    $process = proc_open([$program, $mode], [0 => ['pipe', 'r'], 1 => ['pipe', 'w'], 2 => ['pipe', 'w']], $pipes);
    if (!is_resource($process)) throw new RuntimeException('Не удалось запустить партнёра');
    try {
        stream_set_timeout($pipes[1], 5);
        $port = (int) fgets($pipes[1]);
        check($port > 0);
        $test($port,$pipes[1]);
    } finally {
        proc_terminate($process);
        foreach ($pipes as $pipe) fclose($pipe);
        proc_close($process);
    }
}
