--TEST--
Failover проверяет все серверы и политику до сетевой попытки
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$server = ['host' => '127.0.0.1'];
foreach ([[], [1 => $server], [$server, []], [['host' => '']], [['host' => "a\0b"]],
    [['host' => 1]], [['host' => str_repeat('x', 2000)]], [['host' => 'x', 'port' => 0]],
    [['host' => 'x', 'port' => '5672']], [['host' => 'x', 'password' => 'secret']],
    [['host' => 'x', 'username' => []]], [['host' => 'x', 'extra' => true]],
    array_fill(0, 33, $server)] as $endpoints) {
    try { Artemis\Connection::connect($endpoints); throw new RuntimeException('Приняты неверные серверы'); }
    catch (Artemis\Exception $e) { check($e->attempts === 0); }
}
foreach ([['maxAttempts' => 0], ['maxAttempts' => 65], ['totalTimeoutMs' => 0],
    ['initialBackoffMs' => -1], ['maxBackoffMs' => 60001], ['maxAttempts' => '2'],
    ['unknown' => true], [10], ['initialBackoffMs' => 10, 'maxBackoffMs' => 9]] as $retry) {
    try { Artemis\Connection::connect([$server], 5000, null, $retry); throw new RuntimeException('Принят неверный retry'); }
    catch (Artemis\Exception $e) { check($e->attempts === 0); }
}
try {
    Artemis\Connection::connect([$server, $server + ['username' => 'user', 'password' => 'secret']]);
    throw new RuntimeException('Не проверена политика SASL');
} catch (Artemis\ConnectionException $e) {
    check($e->phase === 'authentication' && $e->attempts === 0);
    check(strpos($e->getMessage(), 'secret') === false);
}
echo "OK\n";
?>
--EXPECT--
OK
