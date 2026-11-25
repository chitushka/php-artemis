--TEST--
Независимые сессии и каналы не смешивают сообщения
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $a = $c->createSession(); $b = $c->createSession();
$addrA = address(); $addrB = address();
$ra = $a->createReceiver($addrA); $rb = $b->createReceiver($addrB);
$wa = $a->createSender($addrA); $wb = $b->createSender($addrB);
for ($i = 0; $i < 4; $i++) {
    $wa->send(new Artemis\Message('a' . $i)); $wb->send(new Artemis\Message('b' . $i));
}
for ($i = 0; $i < 4; $i++) {
    check($rb->receive()->getBody() === 'b' . $i); check($ra->receive()->getBody() === 'a' . $i);
}
$a->close();
$wb->send(new Artemis\Message('still-open'));
check($rb->receive()->getBody() === 'still-open');
$c->close();
echo "OK\n";
?>
--EXPECT--
OK
