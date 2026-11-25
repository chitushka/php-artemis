--TEST--
Потомки удерживают родителей; закрытые родители делают потомков недоступными
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $address = address();
$r = $s->createReceiver($address); $w = $s->createSender($address);
unset($s, $c); gc_collect_cycles();
$w->send(new Artemis\Message('alive'));
check($r->receive()->getBody() === 'alive');
unset($w, $r); gc_collect_cycles();
$c = connection(); $s = $c->createSession();
$r = $s->createReceiver(address()); $w = $s->createSender(address());
$s->close();
foreach ([function () use ($w) { $w->send(new Artemis\Message()); }, function () use ($r) { $r->receive(1); }] as $call) {
    try { $call(); throw new RuntimeException('Закрытая сессия доступна'); } catch (Artemis\Exception $e) {}
}
$c->close();
$w->close(); $r->close(); unset($w, $r, $s, $c); gc_collect_cycles();
echo "OK\n";
?>
--EXPECT--
OK
