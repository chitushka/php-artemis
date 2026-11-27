--TEST--
Persistent-пул переиспользует очищенные аренды и изолирует объекты, настройки и секреты
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
function lease(string $name, int $prefetch = 1): Artemis\Connection {
    return Artemis\Connection::persistent($name, getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_PORT') ?: 5672),
        getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis', 15000,
        new Artemis\ConnectionOptions(['allowInsecureAuth' => true, 'prefetch' => $prefetch]));
}
Artemis\Connection::clearPersistentPool(); $before = Artemis\Connection::persistentPoolStats();
$c = lease('roundtrip'); $s = $c->createSession(); $addr = address();
$w = $s->createSender($addr); $r = $s->createReceiver($addr);
$w->send(new Artemis\Message('pool')); check($r->receive()->getBody() === 'pool');
try { $c->release(); throw new RuntimeException('В пул возвращены живые потомки'); }
catch (Artemis\Exception $e) {}
unset($s, $w, $r); $c->release(); check(!$c->isOpen());
check(Artemis\Connection::persistentPoolStats()['idle'] === 1);
$c2 = lease('roundtrip'); check($c !== $c2 && $c2->isOpen());
check(Artemis\Connection::persistentPoolStats()['hits'] === $before['hits'] + 1);
try { $c->createSession(); throw new RuntimeException('Переиспользован старый wrapper'); }
catch (Artemis\ConnectionException $e) {}
$c2->release();
$different = lease('roundtrip', 2);
check(Artemis\Connection::persistentPoolStats()['idle'] === 1); $different->release();
$active = lease('active'); Artemis\Connection::clearPersistentPool(); check($active->isOpen()); $active->close();
check(Artemis\Connection::persistentPoolStats()['idle'] === 0);
for ($i = 0; $i < 12; $i++) { $lease = lease('bounded-' . $i); $lease->release(); }
check(Artemis\Connection::persistentPoolStats()['idle'] === 8);
Artemis\Connection::clearPersistentPool();
echo "OK\n";
?>
--EXPECT--
OK
