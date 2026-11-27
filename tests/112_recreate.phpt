--TEST--
Восстановление создаёт новые endpoint, сохраняет адреса и повторную доставку без переноса старого settlement
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $address = address();
$w = $s->createSender($address); $r = $s->createReceiver($address);
try { $s->recreate($c); throw new RuntimeException('Повторно использовано соединение'); }
catch (Artemis\Exception $e) {}
foreach ([$w, $r] as $endpoint) {
    try { $endpoint->recreate($s); throw new RuntimeException('Повторно использован транспорт'); }
    catch (Artemis\Exception $e) {}
}
$w->send(new Artemis\Message('before-disconnect'));
$delivery = $r->receiveDelivery(); check($delivery->getMessage()->getBody() === 'before-disconnect');
$c->close();
$endpoints = [['host' => getenv('ARTEMIS_HOST'), 'port' => (int) (getenv('ARTEMIS_PORT') ?: 5672),
    'username' => getenv('ARTEMIS_USER') ?: 'artemis', 'password' => getenv('ARTEMIS_PASSWORD') ?: 'artemis']];
$c2 = Artemis\Connection::connect($endpoints, 15000, new Artemis\ConnectionOptions(['allowInsecureAuth' => true]));
$s2 = $s->recreate($c2); $w2 = $w->recreate($s2); $r2 = $r->recreate($s2);
check($s !== $s2 && $w !== $w2 && $r !== $r2);
try { $delivery->accept(); throw new RuntimeException('Подтверждена старая доставка'); }
catch (Artemis\Exception $e) {}
$again = $r2->receiveDelivery(); check($again->getMessage()->getBody() === 'before-disconnect');
$again->accept(); $c2->poll(50);
check($r2->receive(50) === null);
try { $w->send(new Artemis\Message('stale')); throw new RuntimeException('Доступен старый канал'); }
catch (Artemis\Exception $e) {}
unset($s, $w, $r, $delivery, $c, $again); gc_collect_cycles();
$w2->send(new Artemis\Message('after-recreate')); check($r2->receive()->getBody() === 'after-recreate');
$c2->close();
echo "OK\n";
?>
--EXPECT--
OK
