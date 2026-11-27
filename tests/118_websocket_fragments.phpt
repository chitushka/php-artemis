--TEST--
WebSocket сохраняет AMQP при фрагментации и обработке ping во время сетевого обмена
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$pipes = []; $process = proc_open([PHP_BINARY, '-n', __DIR__ . '/websocket-peer.inc', 'proxy'],
    [0 => ['pipe', 'r'], 1 => ['pipe', 'w'], 2 => ['pipe', 'w']], $pipes);
check(is_resource($process));
try {
    stream_set_timeout($pipes[1], 10); $port = (int) fgets($pipes[1]); check($port > 0);
    $c = new Artemis\Connection(15000, new Artemis\ConnectionOptions(['webSocketPath' => '/', 'allowInsecureAuth' => true]));
    $c->open('127.0.0.1', $port, getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
    $s = $c->createSession(); $addr = address(); $w = $s->createSender($addr); $r = $s->createReceiver($addr);
    $body = str_repeat("frames\0\xff", 20000); $w->send(new Artemis\Message($body));
    $d = $r->receiveDelivery(); check($d->getMessage()->getBody() === $body); $d->accept(); $c->close();
} finally { proc_terminate($process); foreach ($pipes as $pipe) fclose($pipe); proc_close($process); }
echo "OK\n";
?>
--EXPECT--
OK
