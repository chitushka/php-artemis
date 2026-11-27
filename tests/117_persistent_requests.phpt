--TEST--
Persistent-транспорт сохраняется между двумя PHP-запросами без ссылок на Zend-память прошлого запроса
--SKIPIF--
<?php if (!getenv('ARTEMIS_HOST') || !getenv('ARTEMIS_EXTENSION')) die('skip Требуются ArtemisMQ и путь расширения'); ?>
--FILE--
<?php
require __DIR__ . '/bootstrap.inc';
$socket = stream_socket_server('tcp://127.0.0.1:0');
$port = (int) substr(strrchr(stream_socket_get_name($socket, false), ':'), 1); fclose($socket);
$router = tempnam(sys_get_temp_dir(), 'artemis-requests-');
$code = '<?php require ' . var_export(__DIR__ . '/bootstrap.inc', true) . ';' . <<<'PHP'
$c = Artemis\Connection::persistent('requests', getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_PORT') ?: 5672),
    getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis', 15000,
    new Artemis\ConnectionOptions(['allowInsecureAuth' => true]));
$s = $c->createSession(); $addr = address(); $w = $s->createSender($addr); $r = $s->createReceiver($addr);
$w->send(new Artemis\Message('request')); check($r->receive()->getBody() === 'request');
unset($s, $w, $r); $c->release();
echo serialize(Artemis\Connection::persistentPoolStats());
PHP;
file_put_contents($router, $code);
$log = tempnam(sys_get_temp_dir(), 'artemis-server-');
$pipes = [];
$process = proc_open([getenv('TEST_PHP_EXECUTABLE') ?: PHP_BINARY, '-n', '-d', 'extension=' . getenv('ARTEMIS_EXTENSION'), '-S', '127.0.0.1:' . $port, $router],
    [0 => ['pipe', 'r'], 1 => ['file', $log, 'a'], 2 => ['file', $log, 'a']], $pipes);
try {
    check(is_resource($process));
    $ready = false; $deadline = microtime(true) + (getenv('VALGRIND') === '1' ? 60 : 10);
    do {
        $probe = @stream_socket_client('tcp://127.0.0.1:' . $port, $errno, $error, 0.1);
        if ($probe) { fclose($probe); $ready = true; break; }
        usleep(10000);
    } while (microtime(true) < $deadline);
    check($ready);
    $context = stream_context_create(['http' => ['timeout' => 30]]);
    $one = unserialize(file_get_contents('http://127.0.0.1:' . $port . '/', false, $context), ['allowed_classes' => false]);
    $two = unserialize(file_get_contents('http://127.0.0.1:' . $port . '/', false, $context), ['allowed_classes' => false]);
    check($one['idle'] === 1 && $one['hits'] === 0 && $one['misses'] === 1);
    check($two['idle'] === 1 && $two['hits'] === 1 && $two['misses'] === 1);
} finally {
    if (is_resource($process)) { proc_terminate($process); foreach ($pipes as $pipe) fclose($pipe); proc_close($process); }
    unlink($router); unlink($log);
}
echo "OK\n";
?>
--EXPECT--
OK
