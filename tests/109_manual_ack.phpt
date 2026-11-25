--TEST--
Неподтверждённое сообщение возвращается; accept завершает обработку
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $addr = address();
$r = $s->createReceiver($addr); $w = $s->createSender($addr);
$w->send(new Artemis\Message('redelivery'));
$d = $r->receiveDelivery(); check($d->getMessage()->getBody() === 'redelivery');
$d->release(); $c->poll(30);
$again = $r->receiveDelivery(); check($again->getMessage()->getBody() === 'redelivery');
$again->accept(); $c->poll(30); check($r->receive(30) === null);
$w->send(new Artemis\Message('crash-before-ack'));
$unacked = $r->receiveDelivery(); $c->close();
$c2 = connection(); $r2 = $c2->createSession()->createReceiver($addr);
$redelivered = $r2->receiveDelivery(); check($redelivered->getMessage()->getBody() === 'crash-before-ack');
$redelivered->accept(); $c2->close();
echo "OK\n";
?>
--EXPECT--
OK
