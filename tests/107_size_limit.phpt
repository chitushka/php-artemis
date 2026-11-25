--TEST--
Ограничение кодированного сообщения проверяется до отправки в сеть
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $addr = address();
$r = $s->createReceiver($addr); $w = $s->createSender($addr);
$m = new Artemis\Message(str_repeat('x', 16 * 1024 * 1024));
try { $w->send($m); throw new RuntimeException('Ограничение не сработало'); }
catch (Artemis\Exception $e) { check($c->isOpen()); }
$w->send(new Artemis\Message('small'));
check($r->receive()->getBody() === 'small');
$c->close();
echo "OK\n";
?>
--EXPECT--
OK
