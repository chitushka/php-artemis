<?php
require __DIR__.'/../management.inc';
$fixtures=getenv('ARTEMIS_TLS_FIXTURES');
foreach (['trusted','unknown-ca','wrong-name'] as $mode) managementFixture(function($url)use($fixtures,$mode){
    $options=['caFile'=>$fixtures.'/ca.crt','peerName'=>'localhost','timeoutMs'=>2000];
    if ($mode==='unknown-ca') $options['caFile']=$fixtures.'/other.crt';
    if ($mode==='wrong-name') $options['peerName']='wrong.invalid';
    $m=new Artemis\Management('qpid',$url,$options);
    check($m->read('exact')['status']===($mode==='trusted'?'ok':'transport_error'));
    echo "PASS management HTTPS $mode\n";
},$fixtures);
$expired=sys_get_temp_dir().'/management-expired-'.bin2hex(random_bytes(6)); mkdir($expired);
try {
    copy($fixtures.'/expired.crt',$expired.'/server.crt'); copy($fixtures.'/server.key',$expired.'/server.key');
    managementFixture(function($url)use($fixtures){ $m=new Artemis\Management('qpid',$url,['caFile'=>$fixtures.'/ca.crt','peerName'=>'localhost','timeoutMs'=>2000]); check($m->read('exact')['status']==='transport_error'); echo "PASS management HTTPS expired\n"; },$expired);
} finally { unlink($expired.'/server.crt'); unlink($expired.'/server.key'); rmdir($expired); }
