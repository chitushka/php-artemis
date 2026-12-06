--TEST--
Структурированные исходы, неизвестный результат и таймаут закрытия
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
foreach (['rejected', 'released', 'modified'] as $mode) {
    withPeer($mode, function ($port) use ($mode) {
        $c = new Artemis\Connection(getenv('VALGRIND')==='1'?15000:1000); $c->open('127.0.0.1', $port);
        $w = $c->createSession()->createSender('queue');
        try { $w->send(new Artemis\Message()); throw new RuntimeException('Ожидался outcome'); }
        catch (Artemis\DeliveryException $e) {
            check($e->phase === 'send' && $e->outcome > 0 && !$e->outcomeUnknown);
            if ($mode === 'rejected') check($e->conditionName === 'amqp:unauthorized-access');
        }
        check($c->isOpen()); $c->close();
    });
}
withPeer('no-credit', function ($port) {
    $c = new Artemis\Connection(getenv('VALGRIND') === '1' ? 1500 : 100); $c->open('127.0.0.1', $port);
    $w = $c->createSession()->createSender('queue');
    try { $w->send(new Artemis\Message()); throw new RuntimeException('Ожидался timeout'); }
    catch (Artemis\TimeoutException $e) { check($e->phase === 'send' && !$e->outcomeUnknown); }
    check($c->isOpen()); $c->close();
});
withPeer('unknown', function ($port) {
    $c = new Artemis\Connection(getenv('VALGRIND')==='1'?15000:500); $c->open('127.0.0.1', $port);
    $w = $c->createSession()->createSender('queue');
    try { $w->send(new Artemis\Message()); throw new RuntimeException('Ожидался разрыв'); }
    catch (Artemis\ConnectionException $e) { check($e->outcomeUnknown && $e->phase === 'send'); }
    check(!$c->isOpen());
});
withPeer('close-timeout', function ($port) {
    $c = new Artemis\Connection(getenv('VALGRIND') === '1' ? 1500 : 100); $c->open('127.0.0.1', $port);
    try { $c->close(); throw new RuntimeException('Ожидался close timeout'); }
    catch (Artemis\TimeoutException $e) { check($e->phase === 'close'); }
    check(!$c->isOpen());
});
echo "OK\n";
?>
--EXPECT--
OK
