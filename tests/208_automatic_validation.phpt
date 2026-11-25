--TEST--
Неподдерживаемые значения отклоняются до автоматического подтверждения
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
foreach (['unsupported-property', 'interop', 'multiple-body'] as $mode) {
    withPeer($mode, function ($port) {
        $c = new Artemis\Connection(1000); $c->open('127.0.0.1', $port);
        $r = $c->createSession()->createReceiver('queue');
        try { $r->receive(); throw new RuntimeException('Сообщение подтверждено'); }
        catch (Artemis\DeliveryException $e) { check($e->outcome === 0x25 && !$e->outcomeUnknown); }
        check($c->isOpen());
        $c->close();
    });
}
echo "OK\n";
?>
--EXPECT--
OK
