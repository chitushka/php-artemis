--TEST--
Независимые Open/Begin/Attach/Flow сохраняют null, ноль, типы карт и arrays
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
if (version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '>=')) {
    foreach (['values', 'absent'] as $mode) {
        $pipes = [];
        $p = proc_open([PHP_BINARY, '-n', __DIR__ . '/remote-wire-peer.inc', $mode], [0 => ['pipe','r'], 1 => ['pipe','w'], 2 => ['pipe','w']], $pipes);
        try {
            $port = (int) fgets($pipes[1]); check($port > 0);
            $c = new Artemis\Connection(2000, new Artemis\ConnectionOptions(['capturePeer' => true]));
            $c->open('127.0.0.1', $port);
            $open = $c->getRemoteInfo()['open']; check($open['source'] === 'wire');
            if ($mode === 'absent') {
                check($open['fields']['hostname']['status'] === 'absent');
                check($open['fields']['max-frame-size']['status'] === 'default');
                $c->close(); continue;
            }
            check($open['fields']['hostname']['status'] === 'null');
            check($open['fields']['idle-time-out'] === ['status'=>'present','source'=>'wire','value'=>['type'=>'uint','value'=>'0']]);
            $properties = $open['fields']['properties']['value']; check($properties['type'] === 'map');
            $typed=(new Artemis\Message())->setSection('amqp-value',$properties);
            check(Artemis\Message::fromEncoded($typed->toEncoded())->getSection('amqp-value')['sections'][0]['value']===$properties);
            check($properties['value'][0][0] === ['type'=>'symbol','value'=>'maximum']);
            check($properties['value'][0][1] === ['type'=>'ulong','value'=>'18446744073709551615']);
            check($properties['value'][3][1]['type'] === 'array');
            check($properties['value'][3][1]['value'][1] === ['type'=>'symbol','value'=>'three']);
            check($properties['value'][4][0] === ['type'=>'binary','value'=>"\0\xff"]);
            check($properties['value'][4][1]['value'][1] === ['type'=>'decimal32','value'=>'01234567']);
            $s = $c->createSession(); $s2 = $c->createSession();
            check($s->getRemoteInfo()['begin']['fields']['incoming-window']['value']['value'] === '50');
            $w = $s->createSender('q'); $w2 = $s2->createSender('q2');
            $attach = $w->getRemoteInfo()['attach'];
            check($attach['fields']['max-message-size']['value']['value'] === '18446744073709551615');
            check($attach['fields']['source']['value']['value'][1]['value'][0]['value'] === 'wire-source');
            check($w->getRemoteInfo()['flow']['fields']['link-credit']['value']['value'] === '0');
            $before = $w2->getRemoteInfo()['flow']['revision'];
            $deadline = microtime(true) + 2;
            do { $c->poll(100); $after = $w2->getRemoteInfo()['flow']; } while ($after['fields']['link-credit']['value']['value'] !== '3' && microtime(true) < $deadline);
            check($after['fields']['link-credit']['value']['value'] === '3'); check($after['revision'] !== $before);
            $w->close(); $c->poll(100);
            check($w->getRemoteInfo()['detach']['fields']['error']['value']['type'] === 'described');
            $c->close(); check($w->getRemoteInfo()['attach'] === $attach);
        } finally {
            proc_terminate($p); foreach ($pipes as $pipe) fclose($pipe); proc_close($p);
        }
    }
}
echo "OK\n";
?>
--EXPECT--
OK
