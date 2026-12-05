<?php
require __DIR__.'/../bootstrap.inc';
foreach (['artemis','classic','qpid'] as $host) {
    $provider=$host==='classic'?'activemq-classic':$host;
    $endpoint='http://'.$host.($host==='qpid'?':8080':':8161/'.($host==='artemis'?'console':'api').'/jolokia');
    $m=new Artemis\Management($provider,$endpoint,['allowInsecureHttp'=>true,'timeoutMs'=>2000]);
    check($m->getCatalog()['status']==='transport_error');
    $options=['amqpHostname'=>$host==='artemis'?'broker':'d9','routingType'=>$host==='artemis'?'queue':'neutral'];
    if ($host==='qpid') $options+=['tls'=>true,'caFile'=>'/fixtures/ca.crt','peerName'=>'localhost']; else $options['allowInsecureAuth']=true;
    $c=new Artemis\Connection(10000,new Artemis\ConnectionOptions($options));
    $user=$host==='artemis'?'artemis':'test'; $c->open($host,$host==='qpid'?5671:5672,$user,$user);
    $s=$c->createSession(); $address=$host==='classic'?'queue://d11-disabled':($host==='qpid'?'d9':'d11-disabled');
    $r=$s->createReceiver($address); $w=$s->createSender($address); $w->send(new Artemis\Message('D11-disabled'));
    $d=$r->receiveDelivery(5000); check($d!==null && $d->getMessage()->getBody()==='D11-disabled'); $d->accept(); $c->poll(100); $c->close();
    echo "PASS $provider management-disabled AMQP/manual-ack\n";
}
