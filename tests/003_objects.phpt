--TEST--
Запрет клонирования и сериализации; закрытие неоткрытого соединения
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
foreach ([new Artemis\Message(), new Artemis\Connection()] as $object) {
    try { $copy = clone $object; throw new RuntimeException('Клонирование разрешено'); }
    catch (Error $e) {}
    $denied = false;
    try { serialize($object); } catch (Exception $e) { $denied = true; }
    check($denied);
    $class = get_class($object);
    $denied = false;
    set_error_handler(function ($severity, $message) { throw new ErrorException($message, 0, $severity); });
    try { unserialize('O:' . strlen($class) . ':"' . $class . '":0:{}'); }
    catch (Throwable $e) { $denied = true; }
    finally { restore_error_handler(); }
    check($denied);
}
foreach ([Artemis\Session::class, Artemis\Sender::class, Artemis\Receiver::class] as $class) {
    try { new $class(); throw new RuntimeException('Конструктор доступен'); }
    catch (Error $e) {}
}
$c = new Artemis\Connection();
$c->close(); $c->close();
check(!$c->isOpen());
try { $c->createSession(); } catch (Artemis\Exception $e) { echo "OK\n"; }
?>
--EXPECT--
OK
