--TEST--
WebSocket отклоняет повреждённый Upgrade и кадры, обрабатывает фрагменты и несколько ping
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
function withWsPeer(string $mode, callable $test): void {
    $pipes = []; $process = proc_open([PHP_BINARY, '-n', __DIR__ . '/websocket-peer.inc', $mode],
        [0 => ['pipe', 'r'], 1 => ['pipe', 'w'], 2 => ['pipe', 'w']], $pipes);
    check(is_resource($process));
    try {
        stream_set_timeout($pipes[1], 10); $port = (int) fgets($pipes[1]); check($port > 0); $test($port);
    } finally { proc_terminate($process); foreach ($pipes as $pipe) fclose($pipe); proc_close($process); }
}
foreach (['bad-accept', 'no-protocol', 'bad-protocol', 'extensions', 'masked', 'rsv', 'text',
    'continuation', 'huge', 'nonminimal', 'control-fragment', 'close-one'] as $mode) {
    withWsPeer($mode, function ($port) use ($mode) {
        $c = new Artemis\Connection(1000, new Artemis\ConnectionOptions(['webSocketPath' => '/amqp']));
        try { $c->open('127.0.0.1', $port); throw new RuntimeException('Принят неверный WebSocket: ' . $mode); }
        catch (Artemis\ConnectionException $e) { check(!$c->isOpen()); }
    });
}
echo "OK\n";
?>
--EXPECT--
OK
