--TEST--
Независимый C-партнёр Proton читает и создаёт типизированные сообщения
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('interop', function ($port) {
    $c = new Artemis\Connection(getenv('VALGRIND')==='1'?15000:1000); $c->open('127.0.0.1', $port); $s = $c->createSession();
    $r = $s->createReceiver('queue'); $w = $s->createSender('queue');
    $w->send((new Artemis\Message('php'))->setMessageIdValue(new Artemis\AmqpValue('uuid', '00112233-4455-6677-8899-aabbccddeeff'))
        ->setProperties(['maximum' => new Artemis\AmqpValue('ulong', '18446744073709551615')]));
    $d = $r->receiveDelivery(); $message = $d->getMessage(); $body = $message->getBodyValue();
    check($body[0] === 'proton-c' && $body[1]->getValue() === '18446744073709551615');
    check($body[2]->getType() === 'binary' && $body[2]->getValue() === "\0\xff");
    check($message->getMessageIdValue()->getValue() === '00010203-0405-0607-0809-0a0b0c0d0e0f');
    check($message->getProperties()['maximum']->getValue() === '18446744073709551615');
    $d->accept(); $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
