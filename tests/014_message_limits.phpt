--TEST--
Пределы сообщений проверяются до размножения общих строк в нативном дереве
--INI--
memory_limit=128M
--FILE--
<?php
require __DIR__.'/message.inc';
$m=(new Artemis\Message('baseline'));$before=$m->toEncoded();$large=str_repeat('x',1024*1024);
$node=av('list',array_fill(0,20,av('binary',$large)));
$start=memory_get_usage(true);
try{$m->setSection('amqp-value',$node);check(false);}catch(Artemis\Exception $e){}
check($m->toEncoded()===$before);check(memory_get_peak_usage(true)-$start<64*1024*1024);
try{$m->setBodyValue(array_fill(0,20,new Artemis\AmqpValue('binary',$large)));check(false);}catch(Artemis\Exception $e){}
$properties=[];for($i=0;$i<20;$i++)$properties['x'.$i]=$large;
try{$m->setProperties($properties);check(false);}catch(Artemis\Exception $e){}
check($m->toEncoded()===$before);
$deep=av('null',null);for($i=0;$i<25;$i++)$deep=av('list',[$deep]);
try{$m->setSection('amqp-value',$deep);check(false);}catch(Artemis\Exception $e){}
$nodes=['type'=>'array','elementType'=>'uint','described'=>false,'value'=>array_fill(0,5000,av('uint','0'))];
try{$m->setSection('amqp-value',$nodes);check(false);}catch(Artemis\Exception $e){}
$bytes="\x00\x53\x77\xf0".pack('N',5).pack('N',5000)."\x43";
try{Artemis\Message::fromEncoded($bytes);check(false);}catch(Artemis\Exception $e){}
check($m->toEncoded()===$before);
echo "limits OK\n";
?>
--EXPECT--
limits OK
