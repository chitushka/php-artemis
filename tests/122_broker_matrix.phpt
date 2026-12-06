--TEST--
Единый API: TLS/PLAIN, ANONYMOUS, EXTERNAL и ручная повторная доставка на четырёх брокерах
--SKIPIF--
<?php if (!getenv('ARTEMIS_BROKER_MATRIX')) die('skip Требуется отдельный стенд четырёх брокеров'); ?>
--FILE--
<?php
$lock=getenv('ARTEMIS_BROKER_LOCK');$locked=false;
if($lock){$deadline=microtime(true)+300;while(!($locked=@mkdir($lock))){if(microtime(true)>=$deadline)throw new RuntimeException('Стенд занят другим прогоном');usleep(100000);}}
try{require __DIR__.'/integration/brokers.php';}finally{if($locked)rmdir($lock);}
?>
--EXPECT--
PASS artemis:5671 PLAIN d9 -> d9 roundtrip release redelivery accept
PASS classic:5671 PLAIN queue://d9 -> queue://d9 roundtrip release redelivery accept
PASS qpid:5671 PLAIN d9 -> d9 roundtrip release redelivery accept
PASS rabbitmq:5671 PLAIN /queues/d9 -> /queues/d9 roundtrip release redelivery accept
PASS classic:5672 ANONYMOUS queue://d9 -> queue://d9 roundtrip release redelivery accept
PASS qpid:5673 ANONYMOUS d9 -> d9 roundtrip release redelivery accept
PASS rabbitmq:5671 EXTERNAL /queues/d9 -> /queues/d9 roundtrip release redelivery accept
