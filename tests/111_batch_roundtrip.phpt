--TEST--
Пакетный round-trip с ограниченным окном и prefetch
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = new Artemis\Connection(5000, new Artemis\ConnectionOptions(['allowInsecureAuth' => true, 'prefetch' => 4, 'maxUnsettled' => 4, 'maxBufferedBytes' => 65536]));
$c->open(getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_PORT') ?: 5672), getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
$s = $c->createSession(); $addr = address(); $r = $s->createReceiver($addr); $w = $s->createSender($addr);
$messages = []; for ($i = 0; $i < 30; $i++) $messages[] = new Artemis\Message((string) $i);
$results = $w->sendBatch($messages); check(count($results) === 30);
foreach ($results as $result) check($result['outcome'] === 'accepted');
for ($i = 0; $i < 30; $i++) check($r->receive()->getBody() === (string) $i);
$c->close(); echo "OK\n";
?>
--EXPECT--
OK
