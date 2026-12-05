--TEST--
Пакетная отправка сохраняет индивидуальные исходы и результат при разрыве
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('mixed', function ($port) {
    $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
    $s = $c->createSession()->createSender('queue');
    check($s->sendBatch([]) === []);
    $results = $s->sendBatch(array_fill(0, 9, new Artemis\Message('batch')));
    foreach ($results as $i => $result) check($result['outcome'] === (($i + 1) % 3 === 0 ? 'rejected' : 'accepted'));
    check($c->isOpen()); $c->close();
});
withPeer('unknown', function ($port) {
    $c = new Artemis\Connection(500); $c->open('127.0.0.1', $port);
    try { $c->createSession()->createSender('queue')->sendBatch([new Artemis\Message('batch')]); throw new RuntimeException('Ожидался разрыв'); }
    catch (Artemis\ConnectionException $e) { check($e->outcomeUnknown && $e->results[0]['outcome'] === 'unknown'); }
});
withPeer('normal', function ($port) {
    $c = new Artemis\Connection(1000, new Artemis\ConnectionOptions(['maxMessageBytes' => 128]));
    $c->open('127.0.0.1', $port);
    $results = $c->createSession()->createSender('queue')->sendBatch([new Artemis\Message(str_repeat('x', 4096)), new Artemis\Message('ok')]);
    check($results[0]['outcome'] === 'not_sent' && $results[0]['conditionName'] === 'local:invalid-message');
    check($results[1]['outcome'] === 'accepted'); $c->close();
});
withPeer('no-credit', function ($port) {
    $c = new Artemis\Connection(getenv('VALGRIND') === '1' ? 1500 : 100); $c->open('127.0.0.1', $port);
    try { $c->createSession()->createSender('queue')->sendBatch([new Artemis\Message()]); throw new RuntimeException('Ожидался таймаут'); }
    catch (Artemis\TimeoutException $e) { check(!$e->outcomeUnknown && $e->results[0]['outcome'] === 'not_sent'); }
    check($c->isOpen()); $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
