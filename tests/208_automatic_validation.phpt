--TEST--
Автоматический приём раскрывает ранее неподдерживаемые типы и несколько секций тела
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
foreach (['unsupported-property', 'interop', 'multiple-body'] as $mode) {
    withPeer($mode, function ($port) {
        $c = new Artemis\Connection(getenv('VALGRIND')==='1'?15000:1000); $c->open('127.0.0.1', $port);
        $r = $c->createSession()->createReceiver('queue');
        $message=$r->receive();check($message instanceof Artemis\Message);check(count($message->getSections())>0);
        check($message->getReceivedEncoded()===$message->toEncoded());check($message->getDeliveryInfo()['localSettled']);
        check($c->isOpen());
        $c->close();
    });
}
echo "OK\n";
?>
--EXPECT--
OK
