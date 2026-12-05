--TEST--
Management adapters: JMX partial reads, Qpid metadata, ARM pagination and Monitor
--FILE--
<?php
require __DIR__ . '/management.inc';
managementFixture(function($url) {
    foreach (['artemis','activemq-classic','jolokia'] as $provider) {
        $m = new Artemis\Management($provider,$url.'/jolokia',['allowInsecureHttp'=>true]);
        check($m->getCatalog()['status'] === 'ok'); check($m->getAttributes('test:type=Broker')['status'] === 'ok');
        $r = $m->read('test:type=Broker',['Count','Empty','Denied','Unknown']); check($r['status'] === 'partial'); check(mvalue($r,'Count') === '18446744073709551615'); check(mvalue($r,'Empty') === ''); check($r['attributes']['Denied']['status'] === 'forbidden'); check($r['attributes']['Unknown']['status'] === 'missing');
        $r = $m->read('test:type=Broker'); check(count($r['attributes']) === 3); check($r['partial']);
        $page = $m->listResources('', '', 1); check(count($page['data']['value']) === 1); check($page['nextCursor'] === '1'); check($m->listResources('', $page['nextCursor'], 1)['data']['value'][0]['value'] === 'test:type=Queue,name=a');
        check($m->readMetrics('x')['status'] === 'unsupported');
    }
    $m = new Artemis\Management('qpid',$url,['allowInsecureHttp'=>true]); check(mfield($m->getCatalog()['data'],'Queue') !== null); check($m->getAttributes('queue')['status'] === 'ok');
    $r=$m->listResources('queue','',2); check($r['nextCursor'] === '2'); check($m->listResources('queue','2',2)['nextCursor'] === null);
    $scope='/subscriptions/sub/resourceGroups/rg'; $base=$scope.'/providers/Microsoft.ServiceBus/namespaces/ns'; $calls=0;
    $azure = new Artemis\Management('azure',$url,['allowInsecureHttp'=>true,'scope'=>$scope,'metricNames'=>'ActiveMessages,DeadletteredMessages','metricTimespan'=>'2026-12-01T00:00:00Z/2026-12-01T01:00:00Z','metricInterval'=>'PT1M','tokenProvider'=>function()use(&$calls){$calls++;return 'synthetic-token';}]);
    check($azure->getCatalog()['status'] === 'ok');
    $r=$azure->listResources('','',1); check($r['data']['value'][0]['value'][0][1]['value'] === 'first');
    $r=$azure->listResources('', $r['nextCursor'],1); check($r['data']['value'][0]['value'][0][1]['value'] === 'second'); check(strpos($r['nextCursor'],'0|') === 0);
    $r=$azure->listResources('', $r['nextCursor'],1); check($r['data']['value'][0]['value'][0][1]['value'] === 'third'); check($r['nextCursor'] === null);
    foreach (['/queues/q','/topics/t','/topics/t/subscriptions/s','/topics/t/subscriptions/s/rules/r'] as $child) {
        $r=$azure->read($base.$child,['/properties/lockDuration','/properties/maxDeliveryCount','/properties/vendorNew','premiumOnly']); check($r['status'] === 'partial'); check($r['attributes']['/properties/lockDuration']['value']['value'] === 'PT1M'); check($r['attributes']['/properties/vendorNew']['value']['type'] === 'null');
    }
    check($azure->getMetricDefinitions($base)['status'] === 'ok'); check($azure->readMetrics($base)['status'] === 'ok'); check($calls >= 10);
    $catalog=$azure->getAttributes($base.'/queues/q'); check($catalog['status']==='ok'); check($catalog['attributeCatalog']['/properties/lockDuration']['jsonType']==='string'); check($catalog['attributeCatalog']['/properties/maxDeliveryCount']['declaredType']===null);
    check($azure->read('/subscriptions/other/x')['status'] === 'forbidden'); check($azure->listResources('', '0|http://attacker.invalid/steal')['status'] === 'forbidden');
    $noRole = new Artemis\Management('azure',$url,['allowInsecureHttp'=>true,'scope'=>$scope,'token'=>'wrong']); check($noRole->listResources()['status'] === 'forbidden');
});
echo "management adapters OK\n";
?>
--EXPECT--
management adapters OK
