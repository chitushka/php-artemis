--TEST--
Lossless ulong/UUID/binary, структурированное тело и границы декодирования
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$uuid = new Artemis\AmqpValue('uuid', '00112233-4455-6677-8899-AABBCCDDEEFF');
$large = new Artemis\AmqpValue('ulong', '18446744073709551615');
$binary = new Artemis\AmqpValue('binary', "\0\xff");
check($uuid->getValue() === '00112233-4455-6677-8899-aabbccddeeff');
$m = (new Artemis\Message())->setMessageIdValue($large)->setCorrelationIdValue($uuid)
    ->setAddress('address')->setReplyTo('reply')->setProperties(['binary' => $binary, 'uuid' => $uuid, 'large' => $large])
    ->setAnnotations(['x-opt-test' => ['nested' => [true, null, -5]]])
    ->setBodyValue(['text' => 'тело', 'list' => [1, 2.5, false, null, $large, $binary]]);
$copy = Artemis\Message::fromEncoded($m->toEncoded());
check($copy->getMessageIdValue()->getValue() === $large->getValue());
check($copy->getCorrelationIdValue()->getValue() === $uuid->getValue());
check($copy->getAddress() === 'address' && $copy->getReplyTo() === 'reply');
check($copy->getProperties()['binary']->getValue() === "\0\xff");
check($copy->getProperties()['uuid']->getType() === 'uuid');
check($copy->getProperties()['large']->getValue() === $large->getValue());
check($copy->getBodyValue()['text'] === 'тело' && $copy->getBodyValue()['list'][4]->getValue() === $large->getValue());
check($copy->getAnnotations() === ['x-opt-test' => ['nested' => [true, null, -5]]]);
check($copy->getDeliveryCount() === 0 && !$copy->isRedelivered());
foreach ([['ulong', '18446744073709551616'], ['ulong', '-1'], ['uuid', 'invalid'], ['string', "\xc0\x80"]] as $v) {
    try { new Artemis\AmqpValue(...$v); throw new RuntimeException('Значение принято'); } catch (Artemis\Exception $e) {}
}
$subject = (new Artemis\Message())->setSubject('aXYb')->toEncoded();
foreach (["\x00\x53", "\xd0\xff\xff\xff\xff", "\xa1\x02\xc0\x80", str_repeat("\x00", 80)] as $v) {
    try { Artemis\Message::fromEncoded($v); throw new RuntimeException('Кадр принят'); } catch (Artemis\Exception $e) {}
}
check(Artemis\Message::fromEncoded('')->getSections()===[]);
check(count(Artemis\Message::fromEncoded("\x00\x53\x75\xa0\x01a\x00\x53\x75\xa0\x01b")->getSections())===2);
check(Artemis\Message::fromEncoded(str_replace('aXYb', "a\0Yb", $subject))->getPropertyFields()['subject']['value']['value']==="a\0Yb");
$cycle = []; $cycle['self'] =& $cycle;
try { $m->setBodyValue($cycle); throw new RuntimeException('Цикл принят'); } catch (Artemis\Exception $e) {}
echo "OK\n";
?>
--EXPECT--
OK
