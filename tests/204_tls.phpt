--TEST--
TLS проверяет CA, имя и срок сертификата; mTLS проверяет клиентский сертификат
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM') || !getenv('ARTEMIS_TLS_FIXTURES')) die('skip Требуются TLS fixtures и партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
$dir = getenv('ARTEMIS_TLS_FIXTURES');
$base = ['tls' => true, 'caFile' => "$dir/ca.crt", 'peerName' => 'localhost', 'amqpHostname' => 'independent-vhost', 'capturePeer' => true];
foreach ([['tls', $base], ['tls-mtls', $base + ['certFile' => "$dir/client.crt", 'keyFile' => "$dir/client.key"]]] as $case) {
    withPeer($case[0], function ($port) use ($case) {
        $c = new Artemis\Connection(getenv('VALGRIND') === '1' || PHP_OS_FAMILY === 'Windows' ? 15000 : 1500, new Artemis\ConnectionOptions($case[1]));
        $c->open('127.0.0.1', $port); check($c->isOpen());
        $info = $c->getRemoteInfo(); check($info['transport']['encrypted']);
        check($info['transport']['tls-protocol']['status'] === 'available');
        if (version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '>=')) check($info['open']['source'] === 'wire');
        $c->close(); check($c->getRemoteInfo()['transport']['encrypted']);
    });
}
foreach ([['tls', array_merge($base, ['peerName' => 'wrong.test'])],
    ['tls', array_merge($base, ['caFile' => "$dir/other.crt"])], ['tls-expired', $base], ['tls-mtls', $base]] as $case) {
    withPeer($case[0], function ($port) use ($case) {
        $c = new Artemis\Connection(getenv('VALGRIND') === '1' || PHP_OS_FAMILY === 'Windows' ? 10000 : 1000, new Artemis\ConnectionOptions($case[1]));
        try { $c->open('127.0.0.1', $port); throw new RuntimeException('Неверный сертификат принят'); }
        catch (Artemis\ConnectionException $e) { check(!$c->isOpen()); }
    });
}
echo "OK\n";
?>
--EXPECT--
OK
