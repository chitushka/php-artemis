--TEST--
Транзакция сохраняет отказ commit и неизвестный исход при потере ответа координатора
--SKIPIF--
<?php if (!getenv('ARTEMIS_PEER_PROGRAM')) die('skip Требуется управляемый партнёр'); ?>
--FILE--
<?php
require __DIR__ . '/peer.inc';
foreach (['tx-commit-unknown', 'tx-commit-rejected'] as $mode) {
    withPeer($mode, function ($port) use ($mode) {
        $c = new Artemis\Connection(2000); $c->open('127.0.0.1', $port);
        $tx = $c->createSession()->beginTransaction();
        try { $tx->commit(); throw new RuntimeException('Потерян отказ commit'); }
        catch (Artemis\Exception $e) {
            check($e->phase === 'commit' && $e->outcomeUnknown === ($mode === 'tx-commit-unknown'));
            if ($mode === 'tx-commit-rejected') check($e->conditionName === 'amqp:transaction:rollback');
        }
        check(!$tx->isActive()); $c->close();
    });
}
echo "OK\n";
?>
--EXPECT--
OK
