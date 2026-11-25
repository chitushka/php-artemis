--TEST--
После таймаута получатель остаётся доступен без лишнего кредита
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $address = address();
$r = $s->createReceiver($address); $w = $s->createSender($address);
check($r->receive(20) === null); check($r->receive(20) === null);
foreach ([0, -1] as $timeout) {
    try { $r->receive($timeout); throw new RuntimeException('Неверный таймаут принят'); }
    catch (Artemis\Exception $e) {}
}
$w->send(new Artemis\Message('after-timeout'));
check($r->receive(null)->getBody() === 'after-timeout');
$r->close(); $r->close();
try { $r->receive(20); throw new RuntimeException('Закрытый канал доступен'); } catch (Artemis\Exception $e) {}
$c->close();
echo "OK\n";
?>
--EXPECT--
OK
