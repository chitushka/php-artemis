--TEST--
Тело, свойства, заголовки и стандартные поля сообщения
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$m = new Artemis\Message("тест\0\xff");
check($m->getBody() === "тест\0\xff");
check($m->setBody('') === $m && $m->getBody() === '');
$properties = ['text' => "значение\0", 'int' => PHP_INT_MIN, 'max' => PHP_INT_MAX,
    'float' => 1.5, 'bool' => true, 'false' => false, 'null' => null];
check($m->setProperties($properties) === $m && $m->getProperties() === $properties);
$headers = ['durable' => true, 'priority' => 9, 'ttl' => 12345];
check($m->setHeaders($headers) === $m && $m->getHeaders() === $headers);
check($m->getSubject() === null && $m->getMessageId() === null);
$m->setSubject('тема')->setContentType('application/octet-stream')->setMessageId('id')->setCorrelationId('cid');
check($m->getSubject() === 'тема' && $m->getContentType() === 'application/octet-stream');
check($m->getMessageId() === 'id' && $m->getCorrelationId() === 'cid');
$m->setProperties([]);
check($m->getProperties() === []);
check((new Artemis\Message())->getBody() === '');
echo "OK\n";
?>
--EXPECT--
OK
