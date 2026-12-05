--TEST--
Management HTTP: exact JSON, statuses, bounds, timeout and credential isolation
--FILE--
<?php
require __DIR__ . '/management.inc';
managementFixture(function($url) {
    $m = new Artemis\Management('qpid',$url,['allowInsecureHttp'=>true]);
    $r = $m->read('exact'); check($r['status'] === 'ok');
    check(mvalue($r,'large') === '18446744073709551615'); check(mvalue($r,'decimal') === '-0.12300e+900'); check(mvalue($r,'zero') === '-0');
    check(mfield($r['data'],'nil')['type'] === 'null'); check(mvalue($r,'empty') === ''); check(mfield($r['data'],'list')['type'] === 'array'); check(mfield($r['data'],'object')['type'] === 'object'); check(mvalue($r,'bool') === false); check(mvalue($r,'unicode') === "\xf0\x9f\x9a\x80"); check(mvalue($r,'0') === 'numeric key');
    $r = $m->read('exact',['/a~1b/~0','nil','missing']); check($r['status'] === 'partial'); check($r['attributes']['/a~1b/~0']['value']['value'] === '1'); check($r['attributes']['nil']['status'] === 'ok'); check($r['attributes']['missing']['status'] === 'missing');
    foreach (['duplicate','utf8','surrogate','trailing','badnum','emptybody','truncated','depth','short'] as $bad) check($m->read($bad)['status'] === 'invalid_response');
    foreach ([401=>'forbidden',403=>'forbidden',404=>'missing',405=>'unsupported',429=>'unavailable',500=>'unavailable','redirect'=>'invalid_response'] as $code=>$expected) check($m->read((string)$code)['status'] === $expected);
    $small = new Artemis\Management('qpid',$url,['allowInsecureHttp'=>true,'maxResponseBytes'=>100]); check($small->read('oversize')['status'] === 'limit_exceeded');
    check($m->read('nodes')['status'] === 'limit_exceeded');
    check($m->read('../escape')['status'] === 'missing'); check($m->read('%2e%2e/escape')['status'] === 'missing');
    $short = new Artemis\Management('qpid',$url,['allowInsecureHttp'=>true,'timeoutMs'=>100]); $start=microtime(true);
    $status=$short->read('timeout')['status']; if ($status!=='timeout') throw new RuntimeException('Unexpected timeout status: '.$status);
    check(microtime(true)-$start < (PHP_OS_FAMILY==='Windows'?2:1));
});
managementFixture(function($url) {
    $m = new Artemis\Management('qpid',$url,['allowInsecureHttp'=>true,'username'=>'user','password'=>'secret']); check($m->read('404')['source'] === $url);
});
echo "management HTTP OK\n";
?>
--EXPECT--
management HTTP OK
