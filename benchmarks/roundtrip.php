<?php
$host = getenv('ARTEMIS_HOST') ?: 'broker';
$batch = getenv('BENCH_BATCH') === '1';
$options = class_exists('Artemis\ConnectionOptions')
    ? new Artemis\ConnectionOptions(['allowInsecureAuth' => true, 'prefetch' => $batch ? 32 : 1]) : null;
$connection = $options ? new Artemis\Connection(10000, $options) : new Artemis\Connection(10000);
$connection->open($host, 5672, 'artemis', 'artemis');
$session = $connection->createSession();
$address = 'anycast://benchmark-' . bin2hex(random_bytes(10));
$receiver = $session->createReceiver($address);
$sender = $session->createSender($address);
$count = max(10, min(10000, (int) (getenv('BENCH_COUNT') ?: 500)));
foreach ([32, 32768] as $size) {
    $message = new Artemis\Message(str_repeat('x', $size));
    $warmup = 20;
    for ($i = 0; $i < $warmup; $i++) {
        $sender->send($message);
        if ($receiver->receive()->getBody() !== str_repeat('x', $size)) throw new RuntimeException('Нарушена целостность');
    }
    $latency = [];
    $started = hrtime(true);
    for ($i = 0; $i < $count;) {
        $window = $batch ? min(32, $count - $i) : 1;
        $before = hrtime(true);
        if ($batch) {
            foreach ($sender->sendBatch(array_fill(0, $window, $message)) as $result) {
                if ($result['outcome'] !== 'accepted') throw new RuntimeException('Пакет не принят');
            }
        } else $sender->send($message);
        for ($j = 0; $j < $window; $j++, $i++) {
            if ($receiver->receive()->getBody() !== str_repeat('x', $size)) throw new RuntimeException('Нарушена целостность');
            $latency[] = (hrtime(true) - $before) / 1000000;
        }
    }
    $seconds = (hrtime(true) - $started) / 1000000000;
    sort($latency);
    preg_match('/VmHWM:\s+(\d+)/', file_get_contents('/proc/self/status'), $rss);
    echo json_encode(['label' => getenv('BENCH_LABEL') ?: phpversion('artemis'), 'php' => PHP_VERSION,
        'phpDebug' => (bool) PHP_DEBUG, 'iteration' => (int) (getenv('BENCH_ITERATION') ?: 1), 'warmup' => $warmup,
        'moduleSha256' => getenv('BENCH_EXTENSION') ? hash_file('sha256', getenv('BENCH_EXTENSION')) : null,
        'mode' => $batch ? 'batch32' : 'sequential', 'delayMs' => (int) getenv('BENCH_DELAY_MS'),
        'bytes' => $size, 'count' => $count, 'messagesPerSecond' => $count / $seconds,
        'p50Ms' => $latency[(int) ceil($count * .50) - 1], 'p95Ms' => $latency[(int) ceil($count * .95) - 1],
        'p99Ms' => $latency[(int) ceil($count * .99) - 1], 'peakRssKiB' => (int) ($rss[1] ?? 0)], JSON_UNESCAPED_UNICODE), "\n";
}
$connection->close();
