<?php
require __DIR__ . '/../management.inc';
function nativeNode(array $node) {
    if ($node['type'] === 'object') { $out=[]; foreach ($node['value'] as $pair) $out[$pair[0]]=nativeNode($pair[1]); return $out; }
    if ($node['type'] === 'array') return array_map('nativeNode',$node['value']);
    if ($node['type'] === 'integer' || $node['type'] === 'number') return json_decode($node['value'],true,512,JSON_BIGINT_AS_STRING);
    return $node['value'];
}
function directManagement(string $endpoint, string $user, string $password, string $origin, ?array $body=null): array {
    $headers='Authorization: Basic '.base64_encode($user.':'.$password)."\r\n";
    if ($origin) $headers.='Origin: '.$origin."\r\n";
    $http=['timeout'=>10,'ignore_errors'=>true,'header'=>$headers,'method'=>$body ? 'POST':'GET'];
    if ($body) { $http['header'].="Content-Type: application/json\r\n"; $http['content']=json_encode($body); }
    $response=file_get_contents($endpoint,false,stream_context_create(['http'=>$http]));
    $data=json_decode($response,true,512,JSON_BIGINT_AS_STRING);
    if (!is_array($data)) throw new RuntimeException('Прямой API вернул не JSON: '.$http_response_header[0]);
    return $data;
}
function must($condition, string $label): void { if (!$condition) throw new RuntimeException($label); }
$profiles=[
    ['artemis','http://artemis:8161/console/jolokia','artemis','artemis','http://0.0.0.0','d11','broker','org.apache.activemq.artemis:broker="0.0.0.0"','Name','Version'],
    ['activemq-classic','http://classic:8161/api/jolokia','admin','admin','http://localhost','queue://d11','d9','org.apache.activemq:type=Broker,brokerName=d9','BrokerName','BrokerVersion'],
    ['qpid','http://qpid:8080','test','test','','d9','d9','broker','name','modelVersion'],
];
foreach ($profiles as $profile) {
    [$provider,$endpoint,$user,$password,$origin,$address,$hostname,$broker,$name,$version]=$profile;
    $queueName='d11-'.bin2hex(random_bytes(6));
    if ($provider!=='qpid') $address=($provider==='activemq-classic'?'queue://':'').$queueName;
    $host=$provider==='activemq-classic'?'classic':$provider;
    $options=['allowInsecureHttp'=>true,'username'=>$user,'password'=>$password,'timeoutMs'=>60000,'maxResponseBytes'=>67108864,'maxResponseNodes'=>1048576];
    if ($origin) $options['origin']=$origin;
    $m=new Artemis\Management($provider,$endpoint,$options);
    $catalog=$m->getCatalog(); must($catalog['status']==='ok',$provider.' catalog '.$catalog['status']);
    $direct=directManagement($endpoint.($provider==='qpid'?'/service/metadata':''),$user,$password,$origin,$provider==='qpid'?null:['type'=>'list','config'=>['maxDepth'=>0,'maxCollectionSize'=>0,'maxObjects'=>0,'includeStackTrace'=>false,'includeRequest'=>false]]);
    must(nativeNode($catalog['data'])==($provider==='qpid'?$direct:$direct['value']),$provider.' catalog mismatch');
    $attributes=$m->getAttributes($broker); must($attributes['status']==='ok',$provider.' attributes '.$attributes['status']);
    $r=$m->read($broker,[$name,$version]); must($r['status']==='ok',$provider.' broker read '.$r['status']);
    $direct=directManagement($endpoint.($provider==='qpid'?'/api/latest/broker':''),$user,$password,$origin,$provider==='qpid'?null:['type'=>'read','mbean'=>$broker,'attribute'=>$name]);
    must(mvalue($r,$name)===($provider==='qpid'?$direct[$name]:$direct['value']),$provider.' stable attribute mismatch');
    $all=$m->read($broker); must(in_array($all['status'],['ok','partial'],true),$provider.' read all '.$all['status']);
    $page=$m->listResources($provider==='qpid'?'port':'*:*','',1); must($page['status']==='ok' && count($page['data']['value'])===1 && $page['nextCursor']!==null,$provider.' pagination');
    must($m->listResources($provider==='qpid'?'port':'*:*',$page['nextCursor'],1)['status']==='ok',$provider.' second page');
    $bad=new Artemis\Management($provider,$endpoint,array_merge($options,['password'=>'wrong'])); must($bad->read($broker)['status']==='forbidden',$provider.' denied credentials');
    $disabled=new Artemis\Management($provider,'http://'.$host.':59999',['allowInsecureHttp'=>true,'timeoutMs'=>1000]); must($disabled->read($broker)['status']==='transport_error',$provider.' disabled endpoint');
    $connectionOptions=['amqpHostname'=>$hostname,'routingType'=>$provider==='artemis'?'queue':'neutral'];
    if ($provider==='qpid') $connectionOptions+=['tls'=>true,'caFile'=>getenv('ARTEMIS_MANAGEMENT_CA')?:'/fixtures/ca.crt','peerName'=>'localhost'];
    else $connectionOptions['allowInsecureAuth']=true;
    $c=new Artemis\Connection(5000,new Artemis\ConnectionOptions($connectionOptions));
    $c->open($host,$provider==='qpid'?5671:5672,$provider==='artemis'?'artemis':'test',$provider==='artemis'?'artemis':'test');
    $s=$c->createSession(); $receiver=$s->createReceiver($address); $sender=$s->createSender($address);
    for($i=0;$i<3;$i++) $sender->send(new Artemis\Message('D11-'.$i));
    if ($provider==='artemis') { $queue='org.apache.activemq.artemis:address="'.$queueName.'",broker="0.0.0.0",component=addresses,queue="'.$queueName.'",routing-type="anycast",subcomponent=queues'; $counter='MessageCount'; }
    elseif ($provider==='activemq-classic') { $queue='org.apache.activemq:type=Broker,brokerName=d9,destinationType=Queue,destinationName='.$queueName; $counter='QueueSize'; }
    else { $queue='queue/d9/d9/d9'; $counter='/statistics/queueDepthMessages'; }
    $r=$m->read($queue,[$counter]); must($r['status']==='ok',$provider.' queue read '.serialize($r));
    must((int)$r['attributes'][$counter]['value']['value']>=3,$provider.' dynamic queue count');
    $direct=directManagement($endpoint.($provider==='qpid'?'/api/latest/'.$queue:''),$user,$password,$origin,$provider==='qpid'?null:['type'=>'read','mbean'=>$queue,'attribute'=>$counter]);
    must((int)$r['attributes'][$counter]['value']['value']===($provider==='qpid'?$direct['statistics']['queueDepthMessages']:$direct['value']),$provider.' dynamic direct mismatch');
    for($i=0;$i<3;$i++) { $delivery=$receiver->receiveDelivery(5000); must($delivery!==null && $delivery->getMessage()->getBody()==='D11-'.$i,$provider.' AMQP while management unavailable'); $delivery->accept(); }
    $c->poll(100); $c->close();
    if ($provider==='artemis') {
        $reader=new Artemis\Management($provider,$endpoint,array_merge($options,['username'=>'reader','password'=>'test']));
        $r=$reader->read($broker,[$name,$version]); must($r['status']==='partial' && $r['attributes'][$name]['status']==='ok' && $r['attributes'][$version]['status']==='forbidden','readonly partial role '.serialize($r));
        $denied=new Artemis\Management($provider,$endpoint,array_merge($options,['username'=>'denied','password'=>'test'])); must($denied->read($broker,[$name])['status']!=='ok','denied role');
    } else {
        $reader=new Artemis\Management($provider,$endpoint,array_merge($options,['username'=>'reader','password'=>'test'])); must($reader->read($broker,[$name])['status']==='ok',$provider.' readonly role');
        $denied=new Artemis\Management($provider,$endpoint,array_merge($options,['username'=>'denied','password'=>'test'])); must($denied->read($broker,[$name])['status']==='forbidden',$provider.' denied role');
    }
    echo "PASS $provider catalog/direct schema stable+dynamic attributes pagination denied management-unavailable AMQP/manual-ack\n";
}
