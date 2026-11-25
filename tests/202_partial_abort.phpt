--TEST--
Частичный приём сохраняется через таймаут; abort не уничтожает соединение
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('partial', function ($port) {
    $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
    $r = $c->createSession()->createReceiver('queue');
    check($r->receive(30) === null);
    check($r->receive(1000)->getBody() === 'fragmented'); $c->close();
});
withPeer('abort', function ($port) {
    $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
    $r = $c->createSession()->createReceiver('queue');
    try { $r->receive(); throw new RuntimeException('Ожидался abort'); }
    catch (Artemis\Exception $e) {}
    check($c->isOpen()); check($r->receive()->getBody() === 'fragmented'); $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
