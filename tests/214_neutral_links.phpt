--TEST--
Нейтральные терминусы, виртуальный хост, снимок параметров и recreate
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
$options = new Artemis\ConnectionOptions(['routingType' => 'neutral', 'amqpHostname' => 'test-vhost', 'saslMechanism' => 'ANONYMOUS']);
withPeer('neutral', function ($port) use ($options) {
    $c = new Artemis\Connection(2000, $options); $c->open('127.0.0.1', $port);
    $s = $c->createSession();
    $address = 'overridden';
    $fields = ['address' => &$address, 'durability' => 1, 'expiryPolicy' => 'never', 'timeout' => 17, 'dynamic' => false];
    $sender = $s->createSender('original', ['target' => $fields]);
    $receiver = $s->createReceiver('original', ['source' => $fields + ['distributionMode' => 'move']]);
    $address = 'changed';
    foreach ([['source' => ['durability' => -1]], ['target' => ['expiryPolicy' => 'bad']], ['target' => ['distributionMode' => 'copy']], ['source' => ['dynamic' => 1]], ['source' => ['unknown' => true]], ['unknown' => []]] as $bad) {
        try { $s->createSender('original', $bad); throw new RuntimeException('Приняты неверные параметры'); }
        catch (Artemis\Exception $e) {}
    }
    $c->close();
    withPeer('neutral', function ($nextPort) use ($options, $sender, $receiver) {
        $next = Artemis\Connection::connect([['host' => '127.0.0.1', 'port' => $nextPort]], 2000, $options);
        $session = $next->createSession();
        $sender->recreate($session); $receiver->recreate($session); $next->close();
    });
});
foreach ([['saslMechanism' => 'SCRAM'], ['saslMechanism' => 'EXTERNAL'], ['amqpHostname' => "x\0y"], ['routingType' => 'invalid']] as $bad) {
    try { new Artemis\ConnectionOptions($bad); throw new RuntimeException('Принята неверная настройка'); }
    catch (Artemis\Exception $e) {}
}
echo "OK\n";
?>
--EXPECT--
OK
