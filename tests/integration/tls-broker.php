<?php
$host = getenv('ARTEMIS_HOST') ?: 'broker';
$directory = getenv('ARTEMIS_TLS_FIXTURES');
$base = ['tls' => true, 'caFile' => "$directory/ca.crt", 'peerName' => 'localhost', 'capturePeer' => true];
$transports = getenv('ARTEMIS_TEST_WSS') === '1' ? ['tcp', 'websocket'] : ['tcp'];
$roundtrips = 0; $rejected = 0;
foreach ($transports as $transport) {
$base = ['tls' => true, 'caFile' => "$directory/ca.crt", 'peerName' => 'localhost', 'capturePeer' => true];
if ($transport === 'websocket') $base['webSocketPath'] = '/';
foreach ([5671 => $base, 5673 => $base + ['certFile' => "$directory/client.crt", 'keyFile' => "$directory/client.key"]] as $port => $settings) {
    $connection = new Artemis\Connection(5000, new Artemis\ConnectionOptions($settings));
    $connection->open($host, $port, 'artemis', 'artemis');
    $remote = $connection->getRemoteInfo();
    if (!$remote['transport']['encrypted'] || $remote['transport']['tls-protocol']['status'] !== 'available' ||
        $remote['transport']['tls-cipher']['status'] !== 'available') throw new RuntimeException('Согласованные TLS-параметры недоступны');
    if (version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '>=' ) && $remote['open']['source'] !== 'wire') throw new RuntimeException('Входящий Open не захвачен');
    $session = $connection->createSession();
    $address = 'tls-roundtrip-' . bin2hex(random_bytes(10));
    $receiver = $session->createReceiver($address);
    $sender = $session->createSender($address);
    $sender->send((new Artemis\Message("TLS\0AMQP"))->setProperties(['port' => $port]));
    $delivery = $receiver->receiveDelivery();
    if ($delivery === null || $delivery->getMessage()->getBody() !== "TLS\0AMQP" ||
        $delivery->getMessage()->getProperties() !== ['port' => $port]) throw new RuntimeException('TLS round-trip повреждён');
    $delivery->accept();
    $connection->poll(20);
    if ($receiver->receive(20) !== null) throw new RuntimeException('Подтверждённая доставка повторилась');
    $connection->close();
    $roundtrips++;
}
foreach ([[5671, array_merge($base, ['peerName' => 'wrong.test'])],
    [5671, array_merge($base, ['caFile' => "$directory/other.crt"])], [5673, $base], [5674, $base]] as $case) {
    $connection = new Artemis\Connection(3000, new Artemis\ConnectionOptions($case[1]));
    try {
        $connection->open($host, $case[0], 'artemis', 'artemis');
        throw new RuntimeException('Недоверенное TLS-подключение разрешено');
    } catch (Artemis\ConnectionException $expected) {
        if ($connection->isOpen()) throw new RuntimeException('Ошибочное соединение осталось открытым');
        $rejected++;
    }
}
}
echo "Artemis TLS/mTLS/WSS: $roundtrips round-trips, $rejected rejected connections; passed\n";
