<?php
require __DIR__ . '/../bootstrap.inc';
$ports=[];foreach(explode(',',getenv('ARTEMIS_BROKER_PORTS')?:'') as $entry){$pair=explode('=',$entry,2);if(count($pair)===2)$ports[$pair[0]]=(int)$pair[1];}
$fixtures=getenv('ARTEMIS_BROKER_FIXTURES')?:'/fixtures';
if (getenv('ARTEMIS_SERVICEBUS_EMULATOR') === '1') {
    $deadline = microtime(true) + 240;
    $context = stream_context_create(['http' => ['timeout' => 2, 'ignore_errors' => true]]);
    do {
        $http_response_header = [];
        $health = @file_get_contents('http://servicebus:5300/health', false, $context);
        if ($health !== false && isset($http_response_header[0]) && strpos($http_response_header[0], ' 200 ') !== false) break;
        if (microtime(true) >= $deadline) throw new RuntimeException('Эмулятор не подтвердил готовность ресурсов');
        usleep(500000);
    } while (true);
}
$profiles = [
    ['artemis', 5671, 'd9', 'broker', 'artemis', 'artemis'],
    ['classic', 5671, 'queue://d9', 'd9', 'test', 'test'],
    ['qpid', 5671, 'd9', 'd9', 'test', 'test'],
    ['rabbitmq', 5671, '/queues/d9', 'vhost:d9', 'test', 'test'],
    ['classic', 5672, 'queue://d9', 'd9', '', ''],
    ['qpid', 5673, 'd9', 'd9', '', ''],
    ['rabbitmq', 5671, '/queues/d9', 'vhost:d9', '', '', null, 'EXTERNAL'],
];
if (getenv('ARTEMIS_SERVICEBUS_EMULATOR') === '1') $profiles = [
    ['servicebus', 5672, 'd9', 'servicebus', 'RootManageSharedAccessKey', 'SAS_KEY_VALUE'],
    ['servicebus', 5672, 'd9-topic', 'servicebus', 'RootManageSharedAccessKey', 'SAS_KEY_VALUE', 'd9-topic/Subscriptions/d9-subscription'],
];
foreach ($profiles as $profile) {
    list($host, $port, $address, $hostname, $user, $password) = $profile;
    $values = ['routingType' => 'neutral', 'amqpHostname' => $hostname, 'prefetch' => 1, 'capturePeer' => true,
        'saslMechanism' => $user === '' ? 'ANONYMOUS' : 'PLAIN'];
    if ($port === 5671) $values += ['tls' => true, 'caFile' => $fixtures.'/ca.crt', 'peerName' => 'localhost'];
    elseif ($user !== '') $values['allowInsecureAuth'] = true;
    if (($profile[7] ?? '') === 'EXTERNAL') $values = array_merge($values, ['saslMechanism' => 'EXTERNAL', 'certFile' => $fixtures.'/client.crt', 'keyFile' => $fixtures.'/client.key']);
    for ($attempt = 0; ; ++$attempt) {
        $c = new Artemis\Connection(getenv('VALGRIND')==='1'?15000:5000, new Artemis\ConnectionOptions($values));
        try { $c->open(getenv('ARTEMIS_BROKER_HOST')?:$host, $ports[$host.'.'.$port]??$port, $user, $password); break; }
        catch (Artemis\Exception $e) { if ($attempt >= (getenv('ARTEMIS_SERVICEBUS_EMULATOR') === '1' ? 239 : 29)) throw $e; usleep(500000); }
    }
    $s = $c->createSession();
    $receiver = $s->createReceiver($profile[6] ?? $address);
    $sender = $s->createSender($address);
    $remote = $c->getRemoteInfo();
    check($remote['open']['fields']['container-id']['status'] !== 'unavailable');
    if (version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '>=')) {
        check($remote['open']['source'] === 'wire');
        check($s->getRemoteInfo()['begin']['fields']['incoming-window']['status'] === 'present');
        check($sender->getRemoteInfo()['attach']['fields']['role']['value']['type'] === 'bool');
    }
    $body = "D9\0" . bin2hex(random_bytes(16));
    $message = new Artemis\Message($body);
    $message->setProperties(['profile' => $host, 'number' => 42]);
    $sender->send($message);
    $d = $receiver->receiveDelivery(5000);
    check($d !== null && $d->getMessage()->getBody() === $body);
    check($d->getMessage()->getProperties()['number'] === 42);
    $d->release(); $c->poll(100);
    $d = $receiver->receiveDelivery(5000);
    check($d !== null && $d->getMessage()->getBody() === $body);
    $d->accept(); $c->poll(100);
    check($receiver->receiveDelivery(100) === null);
    $c->close();
    printf("PASS %s:%d %s %s -> %s roundtrip release redelivery accept\n", $host, $port, $values['saslMechanism'], $address, $profile[6] ?? $address);
}
