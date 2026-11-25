--TEST--
Проверка аргументов и атомарность изменения свойств
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$m = new Artemis\Message();
$m->setProperties(['saved' => 42])->setHeaders(['priority' => 7]);
$calls = [
    function () { new Artemis\Connection(0); },
    function () { new Artemis\Connection(-1); },
    function () { (new Artemis\Connection())->open(''); },
    function () { (new Artemis\Connection())->open("host\0x"); },
    function () { (new Artemis\Connection())->open('host', 65536); },
    function () { (new Artemis\Connection())->open('host', 0); },
    function () use ($m) { $m->setSubject("x\0y"); },
    function () use ($m) { $m->setProperties(['bad' => []]); },
    function () use ($m) { $m->setProperties([123]); },
    function () use ($m) { $m->setProperties(['' => 1]); },
    function () use ($m) { $m->setHeaders(['priority' => 256]); },
    function () use ($m) { $m->setHeaders(['priority' => 1, 'ttl' => -1]); },
    function () use ($m) { $m->setHeaders(['unknown' => true]); },
    function () use ($m) { $m->setHeaders(['durable' => 1]); },
    function () use ($m) { $m->setBody(str_repeat('x', 16 * 1024 * 1024 + 1)); },
];
foreach ($calls as $call) {
    try { $call(); throw new RuntimeException('Ожидалось исключение'); }
    catch (Artemis\Exception $e) { check($e->getMessage() !== ''); }
}
check($m->getProperties() === ['saved' => 42]);
check($m->getHeaders()['priority'] === 7);
echo "OK\n";
?>
--EXPECT--
OK
