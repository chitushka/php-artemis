<?php
require __DIR__.'/../message.inc';
function nativeClient(array $args): void {
    $pipes=[];$p=proc_open(array_merge([getenv('ARTEMIS_SECTIONS_CLIENT')],$args),[0=>['pipe','r'],1=>['pipe','w'],2=>['pipe','w']],$pipes);
    if(!is_resource($p))throw new RuntimeException('C client launch');
    fclose($pipes[0]);$out=stream_get_contents($pipes[1]);$err=stream_get_contents($pipes[2]);fclose($pipes[1]);fclose($pipes[2]);
    if(proc_close($p)!==0)throw new RuntimeException('C client: '.$out.$err);
}
$ca='/fixtures/ca.crt';$tmp=sys_get_temp_dir().'/d12-'.bin2hex(random_bytes(6));
foreach(['artemis','classic','qpid'] as $broker){
    $user=$broker==='artemis'?'artemis':'test';$hostname=$broker==='artemis'?'broker':'d9';
    $address=$broker==='qpid'?'d9':($broker==='classic'?'queue://':'').'d12-'.bin2hex(random_bytes(4));
    $c=new Artemis\Connection(10000,new Artemis\ConnectionOptions(['tls'=>true,'caFile'=>$ca,'peerName'=>'localhost','amqpHostname'=>$hostname,'routingType'=>$broker==='artemis'?'queue':'neutral','capturePeer'=>true]));
    $c->open($broker,5671,$user,$user);$session=$c->createSession();$r=$session->createReceiver($address);$s=$session->createSender($address);
    foreach(['data','sequence','value'] as $form){
        if(!isset($r))$r=$session->createReceiver($address);
        nativeClient(['fixture',$form,$tmp.'.fixture']);$fixture=Artemis\Message::fromEncoded(file_get_contents($tmp.'.fixture'));
        nativeClient(['send',$broker,'5671',$user,$user,$hostname,$address,$ca,$form,$tmp.'.unused']);
        $d=$r->receiveDelivery(10000);check($d!==null);$m=$d->getMessage();check($m->getReceivedEncoded()===$m->toEncoded());
        $received=sectionValues($m->getSections());$expected=sectionValues($fixture->getSections());
        $bodyName=$form==='data'?'data':($form==='sequence'?'amqp-sequence':'amqp-value');
        check($m->getSection($bodyName)['sections']!==[]);
        // Секции тела сравниваются по типам и границам; служебные поля брокер вправе изменить.
        $body=function($rows)use($bodyName){return array_values(array_filter($rows,function($row)use($bodyName){return $row['name']===$bodyName;}));};
        check($body($received)===$body($expected));
        $d->accept();$r->close();unset($r);$s->send($m);
        nativeClient(['receive',$broker,'5671',$user,$user,$hostname,$address,$ca,$form,$tmp.'.received']);
        $back=Artemis\Message::fromEncoded(file_get_contents($tmp.'.received'));check($body(sectionValues($back->getSections()))===$body($received));
        $changed=[];foreach($expected as $section){if($section['name']===$bodyName)continue;$actual=$m->getSection($section['name'])['sections'];if(!$actual || $actual[0]['value']!==$section['value'])$changed[]=$section['name'];}
        file_put_contents('/results/'.$broker.'-'.$form.'.json',json_encode(['before'=>base64_encode($fixture->toEncoded()),'received'=>base64_encode($m->getReceivedEncoded()),'returned'=>base64_encode($back->toEncoded()),'changedSections'=>$changed],JSON_PRETTY_PRINT)."\n");
        echo 'PASS '.$broker.' '.$form.' C->PHP->C; broker changes='.implode(',',$changed)."\n";
    }
    if($broker==='artemis'){
        $r=$session->createReceiver($address);$full=Artemis\Message::fromEncoded(file_get_contents($tmp.'.fixture'));
        $body=$full->getSection('amqp-value')['sections'][0]['value'];
        $tx=$session->beginTransaction();$tx->send($s,$full);check($s->getLastDelivery()->getMessage()->toEncoded()===$full->toEncoded());$tx->commit();
        $op=$r->receiveAsync(10000);$deadline=microtime(true)+15;while(!$op->isComplete() && microtime(true)<$deadline)$c->poll(10);
        check($op->isComplete());$d=$op->getResult();check($d instanceof Artemis\Delivery);check($d->getMessage()->getSection('amqp-value')['sections'][0]['value']===$body);$d->accept();
        echo "PASS artemis full-sections Transaction::send -> receiveAsync\n";
        $op=$s->sendAsync($full);$snapshot=$op->getDelivery();$deadline=microtime(true)+15;while(!$op->isComplete() && microtime(true)<$deadline)$c->poll(10);
        check($op->isComplete());$op->getResult();check($snapshot->getMessage()->toEncoded()===$full->toEncoded());
        $m=$r->receive(10000);check($m instanceof Artemis\Message);check($m->getSection('amqp-value')['sections'][0]['value']===$body);check($m->getDeliveryInfo()['localSettled']);
        echo "PASS artemis full-sections sendAsync -> receive\n";
    }
    $c->close();
}
foreach(glob($tmp.'.*') as $file)unlink($file);
