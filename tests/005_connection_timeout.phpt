--TEST--
Таймаут AMQP handshake при молчащем TCP-сервере
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$server = stream_socket_server('tcp://127.0.0.1:0', $errno, $error);
check($server !== false);
$port = (int) substr(strrchr(stream_socket_get_name($server, false), ':'), 1);
$c = new Artemis\Connection(100);
$start = microtime(true);
try { $c->open('127.0.0.1', $port); throw new RuntimeException('Ожидался таймаут'); }
catch (Artemis\TimeoutException $e) { check(!$c->isOpen()); }
check(microtime(true) - $start < 3);
fclose($server);
echo "OK\n";
?>
--EXPECT--
OK
