--TEST--
Все секции, точные AMQP-типы, отсутствие, null и многосекционные тела
--FILE--
<?php
require __DIR__.'/message.inc';
foreach(['data','sequence','value','none'] as $form) {
    $sections=messageSections($form);$m=(new Artemis\Message())->setSections($sections);
    check(sectionValues($m->getSections())===$sections);
    $bytes=$m->toEncoded();$copy=Artemis\Message::fromEncoded($bytes);check($copy->toEncoded()===$bytes);check(sectionValues($copy->getSections())===$sections);
    check($copy->getReceivedEncoded()===null && $copy->getPreparedEncoded()===null);
    check($copy->getHeaderFields()['durable']['value']===av('bool',false));check($copy->getHeaderFields()['priority']['value']===av('ubyte','0'));
    check($copy->getPropertyFields()['user-id']['value']===av('binary',"\0user"));check($copy->getPropertyFields()['creation-time']['value']===av('timestamp','-9223372036854775808'));
    check($copy->getPropertyFields()['group-sequence']['value']===av('uint','4294967295'));
    check($copy->getHeaderFields()['priority']['default']===av('ubyte','4'));
    if($form==='data'||$form==='sequence') { try{$copy->getBody();check(false);}catch(Artemis\Exception $e){} }
    try{$copy->getSubject();check(false);}catch(Artemis\Exception $e){}
}
$m=(new Artemis\Message())->setSections([]);check($m->toEncoded()==='');check($m->getSections()===[]);check($m->getSection('header')['status']==='absent');
check($m->getHeaderFields()['priority']['status']==='absent');
$m->setHeaderFields(['durable'=>av('null',null),'priority'=>av('ubyte','4')]);
check($m->getHeaderFields()['durable']['status']==='null');check($m->getHeaderFields()['priority']['status']==='present');check($m->getHeaderFields()['ttl']['status']==='absent');
$m->setPropertyFields(['user-id'=>av('binary',''),'creation-time'=>av('timestamp','0')]);check($m->getPropertyFields()['message-id']['status']==='null');check($m->getPropertyFields()['reply-to-group-id']['status']==='absent');
$m->setSection('header',null);check($m->getSection('header')['status']==='absent');
$m->setSection('amqp-value',av('null',null));check($m->getSection('amqp-value')['sections'][0]['value']===av('null',null));
$m->setSection('data',av('binary',''));check($m->getSection('amqp-value')['status']==='absent');check($m->getSection('data')['sections'][0]['value']===av('binary',''));
$m->setSection('data',null);check($m->getSection('data')['status']==='absent');
$arrays=[
    ['type'=>'array','elementType'=>'uint','described'=>true,'descriptors'=>[av('ulong','1'),av('symbol','outer')],'value'=>[av('uint','3'),av('uint','4294967295')]],
    ['type'=>'array','elementType'=>'list','described'=>true,'descriptors'=>[av('ulong','1'),av('ulong','2')],'value'=>[]],
    ['type'=>'array','elementType'=>'array','described'=>false,'value'=>[['type'=>'array','elementType'=>'bool','described'=>false,'value'=>[av('bool',true),av('bool',false)]]]],
];
foreach($arrays as $array){$m->setSections([section('amqp-value',$array)]);$copy=Artemis\Message::fromEncoded($m->toEncoded());check($copy->getSections()[0]['value']===$array);}
$raw=hex2bin('005377e01002005301005302700000000300000004');
// Оба элемента используют одну цепочку из двух described-конструкторов.
$copy=Artemis\Message::fromEncoded($raw);check($copy->toEncoded()===$raw);check($copy->getSections()[0]['value']['descriptors']===[av('ulong','1'),av('ulong','2')]);
echo "sections OK\n";
?>
--EXPECT--
sections OK
