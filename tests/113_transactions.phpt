--TEST--
Локальные транзакции AMQP атомарно подтверждают отправки и ручные доставки
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST')) die('skip Требуется ArtemisMQ'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$c = connection(); $s = $c->createSession(); $addr = address();
$w = $s->createSender($addr); $r = $s->createReceiver($addr);
try { $tx = $s->beginTransaction(); }
catch (Artemis\Exception $e) { throw new RuntimeException('declare: outcome=' . $e->outcome . ' condition=' . $e->conditionName, 0, $e); }
check($tx->isActive());
$tx->send($w, new Artemis\Message('committed'));
check($w->getLastDelivery()->getMessage()->getBody()==='committed');
check($w->getLastDelivery()->getInfo()['outcome']['value']==='36');
check($r->receive(50) === null);
$tx->commit(); check(!$tx->isActive());
check($r->receive()->getBody() === 'committed');
$tx = $s->beginTransaction(); $tx->send($w, new Artemis\Message('rolled-back')); $tx->rollback();
check($r->receive(50) === null);
$w->send(new Artemis\Message('input'));
$d = $r->receiveDelivery();
$tx = $s->beginTransaction(); $tx->accept($d); $tx->accept($d);
try { $d->accept(); throw new RuntimeException('Обойдена транзакция'); }
catch (Artemis\Exception $e) {}
$tx->send($w, new Artemis\Message('output')); $tx->rollback();
$again = $r->receiveDelivery(); check($again->getMessage()->getBody() === 'input');
$tx = $s->beginTransaction(); $tx->accept($again); $tx->send($w, new Artemis\Message('output')); $tx->commit();
check($r->receive()->getBody() === 'output'); check($r->receive(50) === null);
$other = $c->createSession()->createSender($addr);
$tx = $s->beginTransaction();
try { $tx->send($other, new Artemis\Message('wrong-session')); throw new RuntimeException('Принята другая сессия'); }
catch (Artemis\Exception $e) {}
$tx->rollback(); $c->close();
$c = connection(); $s = $c->createSession(); $w = $s->createSender($addr);
$tx = $s->beginTransaction(); $tx->send($w, new Artemis\Message('abandoned'));
unset($tx); check(!$c->isOpen());
$c2 = connection(); $r = $c2->createSession()->createReceiver($addr); check($r->receive(100) === null); $c2->close();
echo "OK\n";
?>
--EXPECT--
OK
