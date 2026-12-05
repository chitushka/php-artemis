--TEST--
AMQP WebSocket обменивается бинарным телом, свойствами и ручными подтверждениями
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = new Artemis\Connection(15000, new Artemis\ConnectionOptions(['webSocketPath' => '/', 'allowInsecureAuth' => true, 'capturePeer' => true]));
$c->open(getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_WS_PORT') ?: 61616), getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
if (version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '>=')) check($c->getRemoteInfo()['open']['source'] === 'wire');
$s = $c->createSession(); $addr = address(); $r = $s->createReceiver($addr); $w = $s->createSender($addr);
$body = str_repeat("binary\0\xff", 20000);
$w->send((new Artemis\Message($body))->setProperties(['transport' => 'websocket']));
$d = $r->receiveDelivery(); check($d->getMessage()->getBody() === $body);
check($d->getMessage()->getProperties()['transport'] === 'websocket');
$d->accept(); $c->poll(30); check($r->receive(30) === null);
$c->close(); check(!$c->isOpen());
echo "OK\n";
?>
--EXPECT--
OK
