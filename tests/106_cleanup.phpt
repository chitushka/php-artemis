--TEST--
Повторное создание и освобождение нативных иерархий и сообщений
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
for ($i = 0; $i < 15; $i++) {
    $c = connection(); $s = $c->createSession(); $addr = address();
    $r = $s->createReceiver($addr); $w = $s->createSender($addr);
    for ($j = 0; $j < 5; $j++) {
        $m = (new Artemis\Message('cleanup'))->setProperties(['sequence' => $j]);
        $w->send($m); check($r->receive()->getProperties() === ['sequence' => $j]);
    }
    if ($i % 2) $c->close();
    unset($c, $s, $r, $w, $m); gc_collect_cycles();
}
echo "OK\n";
?>
--EXPECT--
OK
