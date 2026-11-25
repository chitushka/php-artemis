--TEST--
Соединение, сессия, закрытие и запрет повторного открытия
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection();
check($c->isOpen());
$s = $c->createSession();
check($s instanceof Artemis\Session);
$s->close(); $s->close();
$c->close(); $c->close();
check(!$c->isOpen());
try { $c->open(getenv('ARTEMIS_HOST')); } catch (Artemis\Exception $e) { echo "OK\n"; }
?>
--EXPECT--
OK
