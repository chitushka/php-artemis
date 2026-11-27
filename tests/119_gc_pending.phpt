--TEST--
Сборщик циклов безопасно уничтожает незавершённые Operation, Transaction и Delivery
--SKIPIF--
<?php
if (PHP_VERSION_ID >= 80200) die('skip Динамические свойства запрещены');
if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ');
?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
for ($i = 0; $i < 8; $i++) {
    $c = connection(); $s = $c->createSession(); $r = $s->createReceiver(address());
    $op = $r->receiveAsync(); $c->cycle = $op; $op->cycle = $c; $s->cycle = $r; $r->cycle = $s;
    unset($c, $s, $r, $op); gc_collect_cycles();
    $c = connection(); $s = $c->createSession(); $addr = address(); $w = $s->createSender($addr); $r = $s->createReceiver($addr);
    $w->send(new Artemis\Message('gc')); $d = $r->receiveDelivery();
    $tx = $s->beginTransaction(); $tx->accept($d);
    $tx->cycle = $d; $d->cycle = $tx; $c->cycle = $tx;
    unset($c, $s, $w, $r, $d, $tx); gc_collect_cycles();
}
echo "OK\n";
?>
--EXPECT--
OK
