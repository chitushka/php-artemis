--TEST--
Снимки удалённых кадров сохраняют присутствие, defaults, source/target и время жизни
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
withPeer('normal', function ($port) {
    $c = new Artemis\Connection(2000, new Artemis\ConnectionOptions(['capturePeer' => true]));
    $c->open('127.0.0.1', $port);
    $info = $c->getRemoteInfo();
    if (version_compare(ARTEMIS_PROTON_VERSION, '0.40.0', '<')) {
        check($info['capture'] === 'unsupported');
        check($info['open']['fields']['container-id']['source'] === 'proton');
        check($info['open']['fields']['outgoing-locales']['status'] === 'unavailable');
        $c->close(); return;
    }
    check($info['capture'] === 'wire');
    check($info['open']['source'] === 'wire');
    check($info['open']['fields']['container-id']['value'] === ['type' => 'string', 'value' => 'artemis-test-peer']);
    $maximum = $info['open']['fields']['max-frame-size'];
    check(in_array($maximum['status'], ['default', 'null', 'present'], true));
    check(($maximum['effective'] ?? $maximum['value'])['type'] === 'uint');
    $s = $c->createSession(); $sender = $s->createSender('q');
    check($s->getRemoteInfo()['begin']['source'] === 'wire');
    check($sender->getRemoteInfo()['attach']['fields']['target']['value']['type'] === 'described');
    $sender->send(new Artemis\Message('x'));
    check($sender->getRemoteInfo()['flow']['source'] === 'wire');
    $saved = $sender->getRemoteInfo();
    $copy = $c->getRemoteInfo(); $copy['open']['fields']['container-id']['value']['value'] = 'mutated';
    check($c->getRemoteInfo()['open']['fields']['container-id']['value']['value'] === 'artemis-test-peer');
    $c->close();
    check($sender->getRemoteInfo()['attach'] === $saved['attach']);
    check($c->getRemoteInfo()['open'] === $info['open']);
});
withPeer('normal', function ($port) {
    $c = new Artemis\Connection(2000); $c->open('127.0.0.1', $port);
    $info = $c->getRemoteInfo(); check($info['capture'] === 'disabled');
    check($info['open']['fields']['container-id']['source'] === 'proton');
    $s = $c->createSession(); check($s->getRemoteInfo()['begin']['fields']['outgoing-window']['status'] === 'unavailable');
    $c->close();
});
echo "OK\n";
?>
--EXPECT--
OK
