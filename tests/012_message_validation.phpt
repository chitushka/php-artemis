--TEST--
Типизированные сообщения проверяют диапазоны, правила секций, ключи и атомарность
--FILE--
<?php
require __DIR__.'/message.inc';
$m=(new Artemis\Message())->setSections(messageSections('value'));$before=$m->toEncoded();
$bad=[av('ubyte','256'),av('byte','-129'),av('ushort','65536'),av('short','-32769'),av('uint','4294967296'),av('int','2147483648'),
    av('ulong','18446744073709551616'),av('long','-9223372036854775809'),av('timestamp','9223372036854775808'),av('char','55296'),av('char','1114112'),
    av('float','ffff'),av('double','not-a-number'),av('decimal32','fffffffz'),av('decimal128','short'),av('uuid','short'),av('bool',1),av('null',''),av('string',"\xc0\x80"),av('symbol','я'),
    av('described',[av('string','descriptor'),av('null',null)]),av('map',[[av('uint','0'),av('null',null)],[av('uint','0'),av('bool',true)]]),
    ['type'=>'array','elementType'=>'uint','described'=>false,'value'=>[av('uint','1'),av('ulong','1')]],['type'=>'array','elementType'=>'null','value'=>[]]];
$cycle=av('list',[]);$cycle['value'][]=&$cycle;$bad[]=$cycle;
foreach($bad as $node){try{$m->setSection('amqp-value',$node);check(false);}catch(Artemis\Exception $e){}check($m->toEncoded()===$before);}
$invalid=[[section('header',av('list',[av('uint','1')]))],[section('properties',av('list',[av('int','1')]))],
    [section('application-properties',av('map',[[av('symbol','x'),av('int','1')]]))],
    [section('application-properties',av('map',[[av('string','x'),av('list',[])]]))],
    [section('footer',av('map',[[av('string','x'),av('null',null)]]))],
    [section('data',av('binary','a')),section('amqp-sequence',av('list',[]))],
    [section('amqp-value',av('null',null)),section('amqp-value',av('null',null))],
    [section('header',av('list',[])),section('header',av('list',[]))],
    [section('footer',av('map',[])),section('data',av('binary','x'))]];
foreach($invalid as $sections){try{$m->setSections($sections);check(false);}catch(Artemis\Exception $e){}check($m->toEncoded()===$before);}
foreach(["\x00\x53\x77\x56\x02","\x00\x53\x77\x73\x00\x00\xd8\x00","\x00\x53\x77\xe0\x02\x00\x40",
    "\x00\x53\x77\xe0\x03\x02\x70", "\x00\x53\x70\xc0\x02\x01\x43", "\x00\x53\x74\xc1\x0d\x04\xa1\x01x\x43\xa1\x01x\x70\x00\x00\x00\x00"] as $bytes){
    try{Artemis\Message::fromEncoded($bytes);check(false);}catch(Artemis\Exception $e){}
}
echo "validation OK\n";
?>
--EXPECT--
validation OK
