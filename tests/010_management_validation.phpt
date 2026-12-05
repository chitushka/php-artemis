--TEST--
Management: validation, isolated custom adapters and garbage collection
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
foreach ([['qpid','http://localhost'], ['qpid','https://user:secret@localhost'], ['qpid','https://localhost?token=secret'], ['qpid','https://localhost#x'], ['qpid','file:///x'], ['qpid','https://localhost', ['unknown'=>true]], ['qpid','https://localhost',['timeoutMs'=>0]], ['qpid','https://localhost',['token'=>"secret\r\nx"]]] as $args) {
    try { new Artemis\Management(...$args); check(false); } catch (Artemis\Exception $e) { check(strpos($e->getMessage(), 'secret') === false); }
}
$m = new Artemis\Management('unknown','https://localhost'); check($m->getCatalog()['status'] === 'unsupported');
$calls = [];
$m = new Artemis\Management('custom','https://localhost', ['adapter'=>function ($operation, $args) use (&$calls) { $calls[] = [$operation,$args]; return ['status'=>'ok','data'=>['custom'=>true]]; }]);
check($m->read('a',['x'])['data']['custom']); check($calls === [['read',['resource'=>'a','attributes'=>['x']]]]);
check($m->listResources('a','',2)['status'] === 'ok');
check($m->listResources('a','provider-opaque-cursor',2)['status'] === 'ok');
$m = new Artemis\Management('custom','https://localhost',['adapter'=>function(){ return null; }]); check($m->getCatalog()['status'] === 'invalid_response');
try { $m->__construct('custom','https://localhost'); check(false); } catch (Artemis\Exception $e) {}
try { $m->listResources('', '', 0); check(false); } catch (Artemis\Exception $e) {}
try { $m->read('a',[1]); check(false); } catch (Artemis\Exception $e) {}
$owner = new stdClass; $owner->m = new Artemis\Management('custom','https://localhost',['adapter'=>function()use($owner){ return ['status'=>'ok']; }]);
unset($owner, $m); check(gc_collect_cycles() > 0);
echo "management validation OK\n";
?>
--EXPECT--
management validation OK
