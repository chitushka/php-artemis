<?php
require dirname(__DIR__) . '/peer.inc';
withPeer('drop-link', function ($port) {
    $connection = new Artemis\Connection(1000);
    $connection->open('127.0.0.1', $port);
    try {
        $connection->createSession()->createSender('queue');
        for ($i = 0; $i < 10; $i++) $connection->poll(100);
        throw new RuntimeException('Разрыв до передачи не обнаружен');
    } catch (Artemis\ConnectionException $expected) {
        check(!$expected->outcomeUnknown && !$connection->isOpen());
    }
});
foreach ([32, 2097152] as $size) {
    withPeer('unknown', function ($port) use ($size) {
        $connection = new Artemis\Connection(1000);
        $connection->open('127.0.0.1', $port);
        $sender = $connection->createSession()->createSender('queue');
        try {
            $sender->send(new Artemis\Message(str_repeat('x', $size)));
            throw new RuntimeException('Разрыв передачи не обнаружен');
        } catch (Artemis\Exception $expected) {
            check($expected instanceof Artemis\ConnectionException || $expected instanceof Artemis\TimeoutException);
            check($expected->phase === 'send' && $expected->outcomeUnknown && !$connection->isOpen());
        }
    });
}
for ($iteration = 0; $iteration < 5; $iteration++) {
    withPeer('partial', function ($port) {
        $connection = new Artemis\Connection(1000);
        $connection->open('127.0.0.1', $port);
        $session = $connection->createSession();
        $receiver = $session->createReceiver('queue');
        $message = $receiver->receive(250);
        if ($message === null) $message = $receiver->receive(1000);
        check($message !== null && $message->getBody() === 'fragmented');
        $session->createSender('queue')->send(new Artemis\Message('after-timeout'));
        $connection->close();
    });
}
echo "Failure timing: 3 disconnect cases, 5 timeout/readiness iterations; passed\n";
