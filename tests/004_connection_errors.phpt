--TEST--
Ошибки хоста и порта становятся исключениями PHP
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
foreach (['127.0.0.1', 'php-artemis-does-not-exist.invalid'] as $host) {
    $c = new Artemis\Connection(1000);
    try { $c->open($host, 1); throw new RuntimeException('Подключение неожиданно удалось'); }
    catch (Artemis\Exception $e) { check($e->getMessage() !== '' && !$c->isOpen()); }
    $c->close();
}
echo "OK\n";
?>
--EXPECT--
OK
