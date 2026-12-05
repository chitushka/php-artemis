--TEST--
Снимки независимы при failover, recreate и новой аренде persistent-пула
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$options = new Artemis\ConnectionOptions(['capturePeer' => true, 'allowInsecureAuth' => true]);
$endpoint = ['host'=>getenv('ARTEMIS_HOST'), 'port'=>(int)(getenv('ARTEMIS_PORT') ?: 5672), 'username'=>getenv('ARTEMIS_USER') ?: 'artemis', 'password'=>getenv('ARTEMIS_PASSWORD') ?: 'artemis'];
$c = Artemis\Connection::connect([$endpoint], 5000, $options); $s = $c->createSession(); $sender = $s->createSender(address());
$old = $sender->getRemoteInfo(); $connectionInfo = $c->getRemoteInfo(); $c->close();
$next = Artemis\Connection::connect([$endpoint], 5000, $options); $newSession = $s->recreate($next); $newSender = $sender->recreate($newSession);
check($sender->getRemoteInfo()['attach'] === $old['attach']);
check($newSender->getRemoteInfo()['attach']['fields']['name']['status'] !== 'unavailable' || version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '<'));
check($c->getRemoteInfo()['open'] === $connectionInfo['open']); $next->close();
Artemis\Connection::clearPersistentPool();
$lease = function () use ($endpoint, $options) { return Artemis\Connection::persistent('metadata', $endpoint['host'], $endpoint['port'], $endpoint['username'], $endpoint['password'], 5000, $options); };
$one = $lease(); $snapshot = $one->getRemoteInfo(); $one->release();
$before = Artemis\Connection::persistentPoolStats()['hits']; $two = $lease();
check(Artemis\Connection::persistentPoolStats()['hits'] === $before + 1);
$modified = $two->getRemoteInfo(); $modified['open']['fields']['container-id']['value']['value'] = 'changed';
check($one->getRemoteInfo()['open'] === $snapshot['open']);
check($two->getRemoteInfo()['open']['fields']['container-id']['value']['value'] !== 'changed');
$two->release(); Artemis\Connection::clearPersistentPool();
if (PHP_VERSION_ID < 80200) {
    for ($i = 0; $i < 3; $i++) {
        $loop = Artemis\Connection::connect([$endpoint], 5000, $options); $session = $loop->createSession(); $link = $session->createSender(address());
        $loop->child = $link; $session->child = $link;
        unset($loop, $session, $link); gc_collect_cycles();
    }
}
echo "OK\n";
?>
--EXPECT--
OK
