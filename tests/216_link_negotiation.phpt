--TEST--
Несовместимый settlement и удалённый max-message-size отклоняются до передачи
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('settled', function ($port) {
    $c = new Artemis\Connection(2000); $c->open('127.0.0.1', $port);
    try { $c->createSession()->createReceiver('q'); throw new RuntimeException('Принят settled'); }
    catch (Artemis\LinkException $e) {}
    $c->close();
});
withPeer('small-limit', function ($port) {
    $c = new Artemis\Connection(2000); $c->open('127.0.0.1', $port);
    $w = $c->createSession()->createSender('q');
    try { $w->send(new Artemis\Message(str_repeat('x', 100))); throw new RuntimeException('Превышен лимит'); }
    catch (Artemis\DeliveryException $e) { check(!$e->outcomeUnknown); }
    $result = $w->sendBatch([new Artemis\Message(str_repeat('x', 100)), new Artemis\Message('ok')]);
    check($result[0]['outcome'] === 'not_sent' && $result[1]['outcome'] === 'accepted');
    $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
