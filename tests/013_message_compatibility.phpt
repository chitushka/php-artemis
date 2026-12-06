--TEST--
Совместимые setters не изменяют остальные исходные секции и типы
--FILE--
<?php
require __DIR__.'/message.inc';
$m=Artemis\Message::fromEncoded((new Artemis\Message())->setSections(messageSections('data'))->toEncoded());
$initial=$m->getSections();$footer=$m->getSection('footer');$body=$m->getSection('data');
$m->setSubject('updated');check($m->getSubject()==='updated');check($m->getSection('footer')===$footer);check($m->getSection('data')===$body);
check($m->getPropertyFields()['group-id']['value']===av('string',"group\0"));check($m->getPropertyFields()['user-id']['value']===av('binary',"\0user"));
$m->setHeaders(['durable'=>false,'priority'=>4,'ttl'=>0]);check($m->getHeaders()===['durable'=>false,'priority'=>4,'ttl'=>0]);
check($m->getHeaderFields()['first-acquirer']['value']===av('bool',true));check($m->getHeaderFields()['delivery-count']['value']===av('uint','0'));
$m->setMessageIdValue(new Artemis\AmqpValue('ulong','18446744073709551615'));check($m->getMessageIdValue()->getValue()==='18446744073709551615');
$m->setProperties(['x'=>1]);check($m->getProperties()===['x'=>1]);check($m->getSection('footer')===$footer);
$m->setAnnotations(['x'=>true]);check($m->getAnnotations()===['x'=>true]);
$m->setBody("changed\0");check($m->getBody()==="changed\0");check(count($m->getSection('data')['sections'])===1);check($m->getSection('footer')===$footer);
$m->setBodyValue(['x'=>new Artemis\AmqpValue('ulong','18446744073709551615')]);check($m->getBodyValue()['x']->getValue()==='18446744073709551615');check($m->getSection('data')['status']==='absent');check($m->getSection('footer')===$footer);
$n=new Artemis\Message('new');check($n->getPreparedEncoded()===null);$n->toEncoded();check($n->getPreparedEncoded()===null);$n->setBody('next');check(Artemis\Message::fromEncoded($n->toEncoded())->getBody()==='next');
echo "compatibility OK\n";
?>
--EXPECT--
compatibility OK
