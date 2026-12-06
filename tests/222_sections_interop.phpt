--TEST--
Независимый Proton C-клиент проверяет все секции в обоих направлениях и отсутствие ACCEPTED у повреждённых сообщений
--FILE--
<?php
require __DIR__.'/peer.inc';require __DIR__.'/message.inc';
foreach(['data','sequence','value'] as $form)withPeer('sections-'.$form,function($port,$output)use($form){
    $c=new Artemis\Connection(getenv('VALGRIND')==='1'?15000:3000,new Artemis\ConnectionOptions(['capturePeer'=>true]));$c->open('127.0.0.1',$port);$s=$c->createSession();$r=$s->createReceiver('queue');$d=$r->receiveDelivery();check($d!==null);
    if(version_compare(ARTEMIS_PROTON_VERSION,'0.40.0','>=')){check($d->getInfo()['messageFormat']['value']===av('uint','0'));check($d->getInfo()['transfer']['source']==='wire');}
    $m=$d->getMessage();$wire=$m->getReceivedEncoded();check($wire===$m->toEncoded());$sections=$m->getSections();check(count($sections)===($form==='value'?7:8));
    check(count($m->getHeaderFields())===5 && count($m->getPropertyFields())===13);check($m->getPropertyFields()['message-id']['value']===av('ulong','18446744073709551615'));
    $bodies=$m->getSection($form==='data'?'data':($form==='sequence'?'amqp-sequence':'amqp-value'))['sections'];check(count($bodies)===($form==='value'?1:2));
    if($form!=='data'){
        $values=$bodies[0]['value']['value'];check($values[3]===av('ubyte','255'));check($values[10]===av('long','-9223372036854775808'));
        check($values[13]===av('float','7f800001'));check($values[14]===av('double','7ff0000000000001'));check($values[17]===av('decimal128',str_repeat("\xa5",16)));
        check($values[26]['type']==='array' && $values[26]['described']);check(count($values[27]['value'])===3);
    }
    $d->accept();$c->poll(50);check(trim(fgets($output))==='ACCEPTED');
    $sender=$s->createSender('queue');$sender->send($m);check(trim(fgets($output))==='ROUNDTRIP');check($sender->getLastDelivery()->getMessage()->toEncoded()===$wire);
    $c->close();check($m->getReceivedEncoded()===$wire);check($d->getInfo()['localSettled']);
});
foreach(['invalid-header','invalid-application'] as $mode)foreach([false,true] as $manual)withPeer($mode,function($port,$output)use($manual){
    $c=new Artemis\Connection(getenv('VALGRIND')==='1'?15000:3000);$c->open('127.0.0.1',$port);$r=$c->createSession()->createReceiver('queue');
    try{$manual?$r->receiveDelivery():$r->receive();check(false);}catch(Artemis\DeliveryException $e){check($e->outcome===0x25);}
    $c->poll(50);check(trim(fgets($output))==='REJECTED');$c->close();
});
withPeer('empty',function($port){$c=new Artemis\Connection(3000);$c->open('127.0.0.1',$port);$m=$c->createSession()->createReceiver('queue')->receive();check($m instanceof Artemis\Message && $m->getSections()===[] && $m->getReceivedEncoded()==='');$c->close();});
if(version_compare(ARTEMIS_PROTON_VERSION,'0.40.0','>=')){
    $pipes=[];$p=proc_open([PHP_BINARY,'-n',__DIR__.'/remote-wire-peer.inc','message-format'],[0=>['pipe','r'],1=>['pipe','w'],2=>['pipe','w']],$pipes);
    try{
        $port=(int)fgets($pipes[1]);check($port>0);$c=new Artemis\Connection(3000,new Artemis\ConnectionOptions(['capturePeer'=>true]));$c->open('127.0.0.1',$port);$r=$c->createSession()->createReceiver('q');
        try{$r->receive();check(false);}catch(Artemis\DeliveryException $e){check($e->outcome===0x25);}$c->poll(50);check(trim(fgets($pipes[1]))==='REJECTED');$c->close();
    }finally{proc_terminate($p);foreach($pipes as $pipe)fclose($pipe);proc_close($p);}
}
echo "independent sections OK\n";
?>
--EXPECT--
independent sections OK
