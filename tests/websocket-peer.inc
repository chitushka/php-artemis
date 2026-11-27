<?php
/* Управляемый сервер проверяет HTTP Upgrade, повреждённые кадры и фрагментацию поверх настоящего AMQP. */
if (PHP_SAPI !== 'cli' || !isset($argv[1])) exit(2);
$mode = $argv[1];
$server = stream_socket_server('tcp://127.0.0.1:0');
echo substr(strrchr(stream_socket_get_name($server, false), ':'), 1), "\n"; flush();
$client = stream_socket_accept($server, 10); fclose($server);
if (!$client) exit(2);
stream_set_timeout($client, 5);
$request = '';
while (strpos($request, "\r\n\r\n") === false && strlen($request) < 16384) {
    $byte = fread($client, 1); if ($byte === '') exit(2); $request .= $byte;
}
if (!preg_match('/Sec-WebSocket-Key: ([^\r\n]+)/i', $request, $match)) exit(2);
$accept = base64_encode(sha1(trim($match[1]) . '258EAFA5-E914-47DA-95CA-C5AB0DC85B11', true));
if ($mode === 'bad-accept') $accept = 'invalid';
$response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\nSec-WebSocket-Accept: $accept\r\n";
if ($mode !== 'no-protocol') $response .= 'Sec-WebSocket-Protocol: ' . ($mode === 'bad-protocol' ? 'stomp' : 'amqp') . "\r\n";
if ($mode === 'extensions') $response .= "Sec-WebSocket-Extensions: permessage-deflate\r\n";
fwrite($client, $response . "\r\n");
$frames = ['masked' => "\x82\x80\0\0\0\0", 'rsv' => "\xc2\0", 'text' => "\x81\1x",
    'continuation' => "\x80\0", 'huge' => "\x82\x7f" . pack('NN', 0, 16777217),
    'nonminimal' => "\x82\x7e\0\1x", 'control-fragment' => "\x09\0", 'close-one' => "\x88\1x"];
if (isset($frames[$mode])) { fwrite($client, $frames[$mode]); usleep(100000); fclose($client); exit; }
if ($mode !== 'proxy') { usleep(100000); fclose($client); exit; }
$broker = stream_socket_client('tcp://' . getenv('ARTEMIS_HOST') . ':' . (getenv('ARTEMIS_PORT') ?: 5672), $errno, $error, 5);
if (!$broker) exit(2);
stream_set_blocking($client, false); stream_set_blocking($broker, false);
$incoming = ''; $toBroker = ''; $toClient = ''; $deadline = microtime(true) + 30; $closing = false;
function wsFrame(string $payload, int $opcode): string {
    $length = strlen($payload);
    return chr($opcode) . ($length < 126 ? chr($length) : "\x7e" . pack('n', $length)) . $payload;
}
while (microtime(true) < $deadline && !feof($client)) {
    if (feof($broker) && !$closing) { $toClient .= wsFrame("\x03\xe8", 0x88); $closing = true; $toBroker = ''; }
    $read = [$client]; if (!feof($broker)) $read[] = $broker;
    $write = [];
    if ($toClient !== '') $write[] = $client;
    if ($toBroker !== '') $write[] = $broker;
    $except = [];
    if (stream_select($read, $write, $except, 0, 10000) === false) break;
    foreach ($write as $stream) {
        if ($stream === $client) { $n = fwrite($client, $toClient); if ($n === false) exit(2); $toClient = substr($toClient, $n); }
        else { $n = fwrite($broker, $toBroker); if ($n === false) exit(2); $toBroker = substr($toBroker, $n); }
    }
    foreach ($read as $stream) {
        $bytes = fread($stream, 16000);
        if ($bytes === false) exit(2);
        if ($stream === $broker && $bytes !== '') {
            $half = max(1, intdiv(strlen($bytes), 2));
            $toClient .= wsFrame(substr($bytes, 0, $half), 2) . wsFrame('first', 0x89)
                . wsFrame('latest', 0x89) . wsFrame(substr($bytes, $half), 0x80);
        } elseif ($stream === $client) $incoming .= $bytes;
    }
    while (strlen($incoming) >= 6) {
        $opcode = ord($incoming[0]) & 15; $code = ord($incoming[1]) & 127; $offset = 2;
        if (!(ord($incoming[1]) & 128)) exit(2);
        if ($code === 127) exit(2);
        if ($code === 126) { if (strlen($incoming) < 8) break; $code = unpack('n', substr($incoming, 2, 2))[1]; $offset = 4; }
        if (strlen($incoming) < $offset + 4 + $code) break;
        $mask = substr($incoming, $offset, 4); $payload = substr($incoming, $offset + 4, $code);
        for ($i = 0; $i < $code; $i++) $payload[$i] = $payload[$i] ^ $mask[$i % 4];
        $incoming = substr($incoming, $offset + 4 + $code);
        if ($opcode === 2 && !$closing) $toBroker .= $payload;
        elseif ($opcode === 2) continue;
        elseif ($opcode === 8) { fclose($broker); fclose($client); exit; }
        elseif ($opcode !== 10) exit(2);
    }
}
fclose($broker); fclose($client);
