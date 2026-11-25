--TEST--
Проверка настроек, лимитов и явное разрешение PLAIN без TLS
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
foreach ([['unknown' => 1], ['tls' => 'yes'], ['prefetch' => 0], ['maxUnsettled' => -1],
    ['maxMessageBytes' => 16777217], ['idleTimeoutMs' => -1], ['caFile' => "x\0y"],
    ['caFile' => '/ca'], ['tls' => true, 'certFile' => '/cert'], ['tls' => true, 'keyPassword' => 'secret']] as $values) {
    try { new Artemis\ConnectionOptions($values); throw new RuntimeException('Принята неверная настройка'); }
    catch (Artemis\Exception $e) {}
}
$c = new Artemis\Connection();
try { $c->open('127.0.0.1', 1, 'user', 'secret'); throw new RuntimeException('PLAIN разрешён'); }
catch (Artemis\ConnectionException $e) { check($e->phase === 'authentication'); }
echo "OK\n";
?>
--EXPECT--
OK
