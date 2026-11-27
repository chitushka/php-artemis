--TEST--
Отказ одного канала не отравляет соединение и другой канал
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('close-link', function ($port) {
    $c = new Artemis\Connection(getenv('VALGRIND') === '1' ? 15000 : 1000); $c->open('127.0.0.1', $port);
    $s = $c->createSession(); $good = $s->createSender('good');
    try { $s->createSender('bad'); throw new RuntimeException('Ожидался отказ'); }
    catch (Artemis\Exception $e) {}
    check($c->isOpen()); $good->send(new Artemis\Message('alive')); $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
