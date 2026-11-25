--TEST--
Сборщик циклов видит внутренние ссылки на родителей
--SKIPIF--
<?php
if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ');
if (PHP_VERSION_ID >= 80200) die('skip Динамические свойства запрещены в PHP 8.2+');
?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
for ($i = 0; $i < 10; $i++) {
    $c = connection(); $s = $c->createSession();
    $w = $s->createSender(address());
    $c->child = $w; $s->child = $w;
    unset($c, $s, $w);
    gc_collect_cycles();
}
for ($i = 0; $i < 5; $i++) {
    $c = connection(); $s = $c->createSession(); $addr = address();
    $r = $s->createReceiver($addr); $w = $s->createSender($addr);
    $w->send(new Artemis\Message('gc-delivery')); $d = $r->receiveDelivery(); $m = $d->getMessage();
    $c->child = $d; $s->child = $d; $m->child = $d;
    unset($c, $s, $r, $w, $d, $m); gc_collect_cycles();
}
echo "OK\n";
?>
--EXPECT--
OK
