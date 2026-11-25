--TEST--
Round-trip бинарного тела, скалярных свойств, заголовков и стандартных полей
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $session = $c->createSession(); $address = address();
$receiver = $session->createReceiver($address);
$sender = $session->createSender($address);
$body = "Привет\0\xff" . str_repeat('AMQP', 300000);
$props = ['text' => 'значение', 'int' => -123, 'max' => PHP_INT_MAX, 'min' => PHP_INT_MIN,
    'float' => 2.5, 'true' => true, 'false' => false, 'null' => null, 'bytes' => "a\0b"];
$m = (new Artemis\Message($body))->setProperties($props)
    ->setHeaders(['durable' => true, 'priority' => 7, 'ttl' => 60000])
    ->setSubject('тема')->setContentType('application/octet-stream')->setMessageId('id-1')->setCorrelationId('cid-1');
$sender->send($m);
$received = $receiver->receive();
check($received instanceof Artemis\Message);
check($received->getBody() === $body && $received->getProperties() === $props);
check($received->getHeaders()['durable'] && $received->getHeaders()['priority'] === 7);
check($received->getHeaders()['ttl'] > 0 && $received->getHeaders()['ttl'] <= 60000);
check($received->getSubject() === 'тема' && $received->getContentType() === 'application/octet-stream');
check($received->getMessageId() === 'id-1' && $received->getCorrelationId() === 'cid-1');
check($receiver->receive(50) === null);
$sender->send(new Artemis\Message(''));
check($receiver->receive()->getBody() === '');
$c->close();
echo "OK\n";
?>
--EXPECT--
OK
