<?php
$options = new Artemis\ConnectionOptions([
    'allowInsecureAuth' => true, 'prefetch' => 8, 'maxUnsettled' => 8,
    'maxBufferedBytes' => 1048576, 'maxMessageBytes' => 4194304,
]);
$connection = new Artemis\Connection(10000, $options);
$connection->open(getenv('ARTEMIS_HOST') ?: 'broker', (int) (getenv('ARTEMIS_PORT') ?: 5672),
    getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
$session = $connection->createSession();
$address = 'buffer-limits-' . bin2hex(random_bytes(10));
$receiver = $session->createReceiver($address);
$sender = $session->createSender($address);
$message = new Artemis\Message(str_repeat('x', 32768));
$allocated = [];
$resident = [];
for ($iteration = 0; $iteration < 100; $iteration++) {
    foreach ($sender->sendBatch(array_fill(0, 16, $message)) as $result) {
        if ($result['outcome'] !== 'accepted') throw new RuntimeException('Пакет не принят');
    }
    $connection->poll(5);
    usleep(5000);
    for ($part = 0; $part < 2; $part++) {
        $held = [];
        for ($i = 0; $i < 8; $i++) {
            $delivery = $receiver->receiveDelivery();
            if ($delivery === null || $delivery->getMessage()->getBody() !== str_repeat('x', 32768)) {
                throw new RuntimeException('Нарушена целостность');
            }
            $held[] = $delivery;
        }
        try {
            $receiver->receiveDelivery(1);
            throw new RuntimeException('Превышен maxUnsettled');
        } catch (Artemis\Exception $expected) {}
        foreach ($held as $delivery) $delivery->accept();
        unset($held, $delivery);
        $connection->poll();
    }
    if ($iteration >= 10) {
        $allocated[] = memory_get_usage();
        preg_match('/VmRSS:\s+(\d+)/', file_get_contents('/proc/self/status'), $rss);
        $resident[] = (int) $rss[1];
    }
}
unset($message);
$large = new Artemis\Message(str_repeat('y', 2097152));
$sender->send($large);
$received = $receiver->receive();
if ($received === null || $received->getBody() !== str_repeat('y', 2097152)) throw new RuntimeException('Большое сообщение повреждено');
unset($large, $received);
$receiver->close();
$sender->close();
$connection->close();
$growth = max($allocated) - min($allocated);
$rssGrowth = max($resident) - min($resident);
if ($growth > 8388608 || $rssGrowth > 16384) throw new RuntimeException('Рост памяти превысил порог сценария');
echo json_encode(['messages' => 1601, 'bytes' => 32768, 'largeBytes' => 2097152,
    'prefetch' => 8, 'maxUnsettled' => 8, 'samplesAfterWarmup' => count($allocated),
    'allocatedSpreadBytes' => $growth, 'rssSpreadKiB' => $rssGrowth,
    'allocatedAfterCloseBytes' => memory_get_usage(), 'status' => 'passed']), "\n";
