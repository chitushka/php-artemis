--TEST--
Именованные аргументы и значения по умолчанию в метаданных PHP 8
--SKIPIF--
<?php if (PHP_VERSION_ID < 80000) die('skip Именованные аргументы требуют PHP 8'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$m = new Artemis\Message(body: 'named');
check($m->setBody(body: 'value')->getBody() === 'value');
$c = new Artemis\Connection(timeoutMs: 20);
$parameters = (new ReflectionMethod($c, 'open'))->getParameters();
check($parameters[1]->getDefaultValue() === 5672);
check($parameters[2]->getDefaultValue() === '');
check((new ReflectionMethod(Artemis\Receiver::class, 'receive'))->getParameters()[0]->getDefaultValue() === null);
echo "OK\n";
?>
--EXPECT--
OK
