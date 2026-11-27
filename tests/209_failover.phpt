--TEST--
Failover перебирает серверы, ограничивает попытки, backoff и общий таймаут
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
$closed = stream_socket_server('tcp://127.0.0.1:0');
$deadPort = (int) substr(strrchr(stream_socket_get_name($closed, false), ':'), 1);
fclose($closed);
$dead = ['host' => '127.0.0.1', 'port' => $deadPort];
withPeer('normal', function ($port) use ($dead) {
    $good = ['host' => '127.0.0.1', 'port' => $port];
    $c = Artemis\Connection::connect([$dead, $good], 10000, null, ['initialBackoffMs' => 5]);
    check($c->isOpen());
    $c->createSession()->createSender('queue')->send(new Artemis\Message('connected'));
    $c->close();
    try {
        Artemis\Connection::connect([$dead, $good], 10000, null, ['maxAttempts' => 1]);
        throw new RuntimeException('Нарушен лимит попыток');
    } catch (Artemis\ConnectionException $e) { check($e->attempts === 1 && $e->endpointIndex === 0); }
});
$start = hrtime(true);
try {
    Artemis\Connection::connect([$dead, $dead], 10000, null,
        ['maxAttempts' => 4, 'initialBackoffMs' => 20, 'maxBackoffMs' => 30]);
    throw new RuntimeException('Ожидалось исчерпание попыток');
} catch (Artemis\ConnectionException $e) {
    check($e->attempts === 4 && $e->endpointIndex === 1 && !$e->outcomeUnknown);
    check((hrtime(true) - $start) / 1000000 >= 70);
}
try {
    Artemis\Connection::connect([$dead], 10000, null,
        ['maxAttempts' => 2, 'initialBackoffMs' => 1000, 'maxBackoffMs' => 1000, 'totalTimeoutMs' => 100]);
    throw new RuntimeException('Задержка превысила общий бюджет');
} catch (Artemis\TimeoutException $e) { check($e->phase === 'connect' && $e->attempts === 1); }
$hanging = stream_socket_server('tcp://127.0.0.1:0');
$port = (int) substr(strrchr(stream_socket_get_name($hanging, false), ':'), 1);
$start = hrtime(true);
try {
    Artemis\Connection::connect([['host' => '127.0.0.1', 'port' => $port]], 10000, null,
        ['maxAttempts' => 3, 'totalTimeoutMs' => 100, 'initialBackoffMs' => 0]);
    throw new RuntimeException('Не ограничено ожидание handshake');
} catch (Artemis\TimeoutException $e) {
    check($e->attempts === 1 && !$e->outcomeUnknown);
    check((hrtime(true) - $start) / 1000000 < 5000);
} finally { fclose($hanging); }
echo "OK\n";
?>
--EXPECT--
OK
