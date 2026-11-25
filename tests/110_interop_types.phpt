--TEST--
Передача типизированных свойств и структурированного тела через ArtemisMQ
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $addr = address();
$r = $s->createReceiver($addr); $w = $s->createSender($addr);
$m = (new Artemis\Message())->setMessageIdValue(new Artemis\AmqpValue('uuid', '00112233-4455-6677-8899-aabbccddeeff'))
    ->setProperties(['maximum' => new Artemis\AmqpValue('ulong', '18446744073709551615')])
    ->setBodyValue(['key' => [1, 'данные', true]])->setReplyTo('response');
$w->send($m); $d = $r->receiveDelivery(); $copy = $d->getMessage();
check($copy->getBodyValue() === ['key' => [1, 'данные', true]]);
check($copy->getProperties()['maximum']->getValue() === '18446744073709551615');
check($copy->getMessageIdValue()->getType() === 'uuid' && $copy->getReplyTo() === 'response');
$d->accept(); $c->close();
echo "OK\n";
?>
--EXPECT--
OK
