--TEST--
Снимки конкретных отправок и settlement доступны после мутации и закрытия соединения
--FILE--
<?php
require __DIR__.'/peer.inc';require __DIR__.'/message.inc';
withPeer('normal',function($port){
    $c=new Artemis\Connection(getenv('VALGRIND')==='1'?15000:3000);$c->open('127.0.0.1',$port);$session=$c->createSession();$s=$session->createSender('queue');check($s->getLastDelivery()===null);
    $m=(new Artemis\Message())->setSections(messageSections('value'));$bytes=$m->toEncoded();check($m->getPreparedEncoded()===null);
    $s->send($m);$sent=$s->getLastDelivery();check($sent instanceof Artemis\Delivery);check($sent->getMessage()->toEncoded()===$bytes);check($m->getPreparedEncoded()===$bytes);
    $info=$sent->getInfo();check($info['direction']==='outgoing' && $info['localSettled'] && $info['remoteState']===av('ulong','36'));check($info['messageFormat']['value']===av('uint','0'));check(is_string($info['tag']));
    $working=$sent->getMessage();$working->setBody('changed copy');check($sent->getMessage()->toEncoded()===$bytes);check($sent->getMessage()->getDeliveryInfo()['direction']==='outgoing');
    try{$sent->accept();check(false);}catch(Artemis\Exception $e){}
    $op=$s->sendAsync($m);$snapshot=$op->getDelivery();check($snapshot instanceof Artemis\Delivery && $snapshot===$s->getLastDelivery());
    $m->setSection('amqp-value',av('string','mutated'));check($snapshot->getMessage()->toEncoded()===$bytes);check($m->getPreparedEncoded()===$bytes);
    $deadline=microtime(true)+20;while(!$op->isComplete() && microtime(true)<$deadline)$c->poll(10);check($op->isComplete() && $op->getResult()===null);check($snapshot->getInfo()['localSettled']);
    $now=$m->toEncoded();$results=$s->sendBatch([$m,$m]);foreach($results as $r){check($r['outcome']==='accepted');check($r['delivery']->getMessage()->toEncoded()===$now);check($r['delivery']->getInfo()['localSettled']);}
    check($results[0]['delivery']!==$results[1]['delivery']);check($results[0]['delivery']->getInfo()['tag']!==$results[1]['delivery']->getInfo()['tag']);
    $baseline=memory_get_usage();$held=[];
    for($i=0;$i<32;$i++){
        $large=new Artemis\Message(str_repeat(chr(65+$i%26),262144));$batch=$s->sendBatch([$large,$large]);
        $held[]=$batch[0]['delivery'];unset($batch,$large);
    }
    check(memory_get_usage()-$baseline<24*1024*1024);foreach($held as $capture)check(strlen($capture->getMessage()->getBody())===262144);
    unset($capture,$held);gc_collect_cycles();check(memory_get_usage()-$baseline<2*1024*1024);
    $pending=[];$senders=[];for($i=0;$i<8;$i++){$senders[]=$session->createSender('queue');$large=new Artemis\Message(str_repeat(chr(65+$i),262144));$pending[]=$senders[$i]->sendAsync($large);$large->setBody('changed');}
    $deadline=microtime(true)+30;do{$complete=true;foreach($pending as $item)if(!$item->isComplete())$complete=false;if(!$complete)$c->poll(10);}while(!$complete && microtime(true)<$deadline);
    check($complete);foreach($pending as $item)check(strlen($item->getDelivery()->getMessage()->getBody())===262144);unset($item,$pending,$large,$senders,$session);
    $c->close();unset($s,$c,$m);gc_collect_cycles();check($snapshot->getMessage()->toEncoded()===$bytes);check($sent->getInfo()['outcome']===av('ulong','36'));
});
withPeer('rejected',function($port){$c=new Artemis\Connection(3000);$c->open('127.0.0.1',$port);$s=$c->createSession()->createSender('queue');try{$s->send(new Artemis\Message('rejected'));check(false);}catch(Artemis\DeliveryException $e){}$info=$s->getLastDelivery()->getInfo();check($info['phase']==='settled' && $info['outcome']===av('ulong','37'));check($info['remote']['condition']['name']==='amqp:unauthorized-access');$c->close();});
withPeer('multiple-body',function($port){$c=new Artemis\Connection(3000);$c->open('127.0.0.1',$port);$d=$c->createSession()->createReceiver('queue')->receiveDelivery();$m=$d->getMessage();check(count($m->getSection('data')['sections'])===2);check($m->getReceivedEncoded()===$m->toEncoded());$d->accept();check($d->getInfo()['localState']===av('ulong','36'));$original=$m->getReceivedEncoded();$m->setBody('changed');check($m->getReceivedEncoded()===$original);$c->close();check($d->getInfo()['localSettled']);});
echo "snapshots OK\n";
?>
--EXPECT--
snapshots OK
