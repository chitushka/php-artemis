--TEST--
Промежуточный RECEIVED не завершает отправку
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('received', function ($port) {
    $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
    $w = $c->createSession()->createSender('queue');
    $w->send(new Artemis\Message('test'));
    check($c->isOpen()); $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
