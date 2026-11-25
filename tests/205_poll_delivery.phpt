--TEST--
Poll поддерживает heartbeat; Delivery удерживает сообщение и проверяет settlement
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('heartbeat', function ($port) {
    $c = new Artemis\Connection(1000, new Artemis\ConnectionOptions(['idleTimeoutMs' => 1000]));
    $c->open('127.0.0.1', $port);
    for ($i = 0; $i < 15; $i++) { usleep(100000); $c->poll(10); }
    $s = $c->createSession(); $s->createSender('queue')->send(new Artemis\Message('alive'));
    $c->poll(); $c->close();
});
withPeer('normal', function ($port) {
    $c = new Artemis\Connection(1000, new Artemis\ConnectionOptions(['maxUnsettled' => 1]));
    $c->open('127.0.0.1', $port); $r = $c->createSession()->createReceiver('queue');
    $d = $r->receiveDelivery(); check($d instanceof Artemis\Delivery && $d->getMessage()->getBody() === 'fragmented');
    try { $r->receiveDelivery(1); throw new RuntimeException('Лимит не действует'); } catch (Artemis\Exception $e) {}
    $d->accept(); $d->accept();
    try { $d->release(); throw new RuntimeException('Двойной outcome'); } catch (Artemis\Exception $e) {}
    $c->close(); check($d->getMessage()->getBody() === 'fragmented');
});
withPeer('normal', function ($port) {
    $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
    $d = $c->createSession()->createReceiver('queue')->receiveDelivery(); $c->close();
    try { $d->accept(); throw new RuntimeException('Закрытая доставка доступна'); } catch (Artemis\Exception $e) {}
});
echo "OK\n";
?>
--EXPECT--
OK
