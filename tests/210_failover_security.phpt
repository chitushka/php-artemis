--TEST--
Failover не повторяет отказ TLS, аутентификации и протокола
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM') || !getenv('ARTEMIS_TLS_FIXTURES')) die('skip Требуются TLS fixtures и партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
$dir = getenv('ARTEMIS_TLS_FIXTURES');
foreach ([['tls', ['tls' => true, 'caFile' => "$dir/ca.crt", 'peerName' => 'wrong.test']],
    ['tls', ['tls' => true, 'caFile' => "$dir/other.crt", 'peerName' => 'localhost']],
    ['tls-expired', ['tls' => true, 'caFile' => "$dir/ca.crt", 'peerName' => 'localhost']]] as $case) {
    withPeer($case[0], function ($port) use ($case) {
        try {
            Artemis\Connection::connect([['host' => '127.0.0.1', 'port' => $port]], 15000,
                new Artemis\ConnectionOptions($case[1]), ['maxAttempts' => 3]);
            throw new RuntimeException('Неверный сертификат принят');
        } catch (Artemis\ConnectionException $e) { check($e->attempts === 1); }
    });
}
withPeer('normal', function ($port) {
    try {
        Artemis\Connection::connect([['host' => '127.0.0.1', 'port' => $port,
            'username' => 'not-anonymous', 'password' => 'secret']], 15000,
            new Artemis\ConnectionOptions(['allowInsecureAuth' => true]), ['maxAttempts' => 3]);
        throw new RuntimeException('Неверная аутентификация принята');
    } catch (Artemis\ConnectionException $e) { check($e->attempts === 1 && !$e->outcomeUnknown); }
});
withPeer('deny-open', function ($port) {
    try {
        Artemis\Connection::connect([['host' => '127.0.0.1', 'port' => $port]], 15000, null, ['maxAttempts' => 3]);
        throw new RuntimeException('Принят запрет соединения');
    } catch (Artemis\ConnectionException $e) {
        check($e->attempts === 1 && $e->conditionName === 'amqp:not-allowed');
    }
});
echo "OK\n";
?>
--EXPECT--
OK
