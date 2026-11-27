--TEST--
Неблокирующие операции выполняются через poll, сохраняют сообщения, таймауты и ошибки
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
foreach ([false, true] as $websocket) {
    if ($websocket) {
        $c = new Artemis\Connection(15000, new Artemis\ConnectionOptions(['webSocketPath' => '/', 'allowInsecureAuth' => true]));
        $c->open(getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_WS_PORT') ?: 61616), getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
    } else $c = connection();
    $s = $c->createSession(); $addr = address(); $w = $s->createSender($addr); $r = $s->createReceiver($addr);
    $message = new Artemis\Message('snapshot');
    $send = $w->sendAsync($message); $message->setBody('changed');
    $receive = $r->receiveAsync();
    check(!$send->isComplete() && !$receive->isComplete());
    try { $send->getResult(); throw new RuntimeException('Возвращён незавершённый результат'); }
    catch (Artemis\Exception $e) {}
    try { $w->send(new Artemis\Message()); throw new RuntimeException('Повторно использован занятый канал'); }
    catch (Artemis\LinkException $e) { check($e->phase === 'busy'); }
    $deadline = microtime(true) + 20;
    while ((!$send->isComplete() || !$receive->isComplete()) && microtime(true) < $deadline) $c->poll(1);
    check($send->isComplete() && $receive->isComplete()); check($send->getResult() === null);
    $d = $receive->getResult(); check($d->getMessage()->getBody() === 'snapshot'); $d->accept();
    check($receive->getResult() === $d);
    $timeout = $r->receiveAsync(30);
    while (!$timeout->isComplete() && microtime(true) < $deadline) $c->poll(10);
    check($timeout->isComplete() && $timeout->getResult() === null);
    $cancel = $r->receiveAsync(); $cancel->cancel(); check($cancel->isComplete());
    try { $cancel->getResult(); throw new RuntimeException('Отмена не сохранила ошибку'); }
    catch (Artemis\DeliveryException $e) { check($e->phase === 'cancel' && !$e->outcomeUnknown); }
    $pending = $r->receiveAsync(); $c->close(); check($pending->isComplete());
    try { $pending->getResult(); throw new RuntimeException('Потеряна ошибка закрытия'); }
    catch (Artemis\ConnectionException $e) {}
}
echo "OK\n";
?>
--EXPECT--
OK
