--TEST--
Асинхронная отправка сохраняет отрицательные и неизвестные исходы, отмена и таймаут не переотправляют сообщение
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
foreach (['rejected', 'released', 'modified', 'unknown', 'no-credit'] as $mode) {
    withPeer($mode, function ($port) use ($mode) {
        $c = new Artemis\Connection(getenv('VALGRIND') === '1' ? 3000 : 200); $c->open('127.0.0.1', $port);
        $w = $c->createSession()->createSender('queue');
        $op = $w->sendAsync(new Artemis\Message('once')); $deadline = microtime(true) + (getenv('VALGRIND') === '1' ? 20 : 5);
        while (!$op->isComplete() && microtime(true) < $deadline) {
            try { $c->poll(1); } catch (Artemis\ConnectionException $e) {}
        }
        check($op->isComplete());
        try { $op->getResult(); throw new RuntimeException('Потерян исход отправки'); }
        catch (Artemis\Exception $e) {
            check($e->outcomeUnknown === ($mode === 'unknown'));
            if ($mode === 'no-credit') check($e instanceof Artemis\TimeoutException);
            if (in_array($mode, ['rejected', 'released', 'modified'], true)) check($e->outcome > 0);
        }
        check($c->isOpen() === ($mode !== 'unknown'));
        $c->close();
    });
}
withPeer('no-credit', function ($port) {
    $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
    $w = $c->createSession()->createSender('queue'); $op = $w->sendAsync(new Artemis\Message());
    $op->cancel(); check($c->isOpen());
    try { $op->getResult(); throw new RuntimeException('Нет ошибки отмены'); }
    catch (Artemis\DeliveryException $e) { check(!$e->outcomeUnknown); }
    $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
