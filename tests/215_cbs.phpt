--TEST--
CBS подтверждает коррелированный ответ, обновляет SAS/JWT и изолирует persistent-контекст
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM') || !getenv('ARTEMIS_TLS_FIXTURES')) die('skip Требуются TLS и партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
$dir = getenv('ARTEMIS_TLS_FIXTURES');
$options = new Artemis\ConnectionOptions(['tls' => true, 'caFile' => "$dir/ca.crt", 'peerName' => 'localhost', 'saslMechanism' => 'ANONYMOUS', 'routingType' => 'neutral']);
withPeer('tls-cbs', function ($port) use ($options) {
    $c = Artemis\Connection::persistent('cbs', '127.0.0.1', $port, '', '', 3000, $options);
    foreach (['jwt', 'servicebus.windows.net:sastoken'] as $type) $c->putToken('sb://test/q', 'test-token', $type, time() + 3600);
    $c->release(); check(!$c->isOpen()); check(Artemis\Connection::persistentPoolStats()['idle'] === 0);
});
foreach (['tls-cbs-denied', 'tls-cbs-correlation'] as $mode) withPeer($mode, function ($port) use ($options) {
    $c = new Artemis\Connection(3000, $options); $c->open('127.0.0.1', $port);
    try { $c->putToken('sb://test/q', 'test-token', 'jwt', time() + 3600); throw new RuntimeException('CBS принял отказ'); }
    catch (Artemis\ConnectionException $e) { check(!$c->isOpen()); check(strpos($e->getMessage(), 'test-token') === false); }
});
echo "OK\n";
?>
--EXPECT--
OK
