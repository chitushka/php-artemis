<?php
/* Независимый wire-партнёр задаёт поля, которые Proton при отправке заменяет defaults. */
if (PHP_SAPI !== 'cli' || !isset($argv[1])) exit(2);
$mode = $argv[1];
$server = stream_socket_server('tcp://127.0.0.1:0');
echo substr(strrchr(stream_socket_get_name($server, false), ':'), 1), "\n"; flush();
$socket = stream_socket_accept($server, 15); fclose($server);
if (!$socket) exit(2);
stream_set_timeout($socket, 10);
function exact($s, int $length): string {
    $result = '';
    while (strlen($result) < $length) { $bytes = fread($s, $length - strlen($result)); if ($bytes === '' || $bytes === false) exit; $result .= $bytes; }
    return $result;
}
function uintValue(int $n): string { return "\x70" . pack('N', $n); }
function textValue(string $s, bool $symbol = false): string { return ($symbol ? "\xb3" : "\xb1") . pack('N', strlen($s)) . $s; }
function listValue(array $items): string { $s = implode('', $items); return "\xd0" . pack('NN', strlen($s) + 4, count($items)) . $s; }
function mapValue(array $items): string { $s = implode('', $items); return "\xd1" . pack('NN', strlen($s) + 4, count($items)) . $s; }
function described(int $code, array $items): string { return "\x00\x53" . chr($code) . listValue($items); }
function frame($s, int $channel, string $value, int $type = 0): void { $packet = pack('NCCn', strlen($value) + 8, 2, $type, $channel) . $value; while ($packet !== '') { $n = fwrite($s, $packet); if (!$n) exit; $packet = substr($packet, $n); } }
function readFrame($s): array { $h = unpack('Nsize/Cdoff/Ctype/nchannel', exact($s, 8)); if ($h['size'] < 8 || $h['size'] > 1048576) exit(2); return [$h['channel'], exact($s, $h['size'] - 8)]; }
function atom(string $s, int &$p) {
    $code = ord($s[$p++]);
    if ($code === 0x40) return null;
    if ($code === 0x41) return true;
    if ($code === 0x42) return false;
    if ($code === 0x43 || $code === 0x44) return 0;
    if ($code === 0x50 || $code === 0x52 || $code === 0x53 || $code === 0x56) return ord($s[$p++]);
    if ($code === 0x60) { $n = unpack('n', substr($s, $p, 2))[1]; $p += 2; return $n; }
    if ($code === 0x70) { $n = unpack('N', substr($s, $p, 4))[1]; $p += 4; return $n; }
    if (in_array($code, [0xa1, 0xa3, 0xb1, 0xb3], true)) {
        $length = $code < 0xb0 ? ord($s[$p++]) : unpack('N', substr($s, $p, 4))[1]; if ($code >= 0xb0) $p += 4;
        $value = substr($s, $p, $length); $p += $length; return $value;
    }
    exit(2);
}
if (exact($socket, 8) !== "AMQP\x03\x01\0\0") exit(2);
fwrite($socket, "AMQP\x03\x01\0\0");
$mechanisms = "\xe0\x0c\x01\xa3\x09ANONYMOUS";
frame($socket, 0, described(0x40, [$mechanisms]), 1);
readFrame($socket); frame($socket, 0, described(0x44, ["\x50\0"]), 1);
if (exact($socket, 8) !== "AMQP\0\x01\0\0") exit(2);
fwrite($socket, "AMQP\0\x01\0\0"); readFrame($socket);
$symbols = "\xe0\x0c\x02\xa3\x03one\x05three";
$properties = mapValue([textValue('maximum', true), "\x80" . str_repeat("\xff", 8), textValue('nil', true), "\x40",
    textValue('empty', true), textValue(''), textValue('array', true), $symbols,
    "\xa0\x02\0\xff", "\x00\x53\x23\x74\x01\x23\x45\x67"]);
if ($mode === 'absent') $open = [textValue('wire-peer')];
else $open = [textValue('wire-peer'), "\x40", uintValue(65536), "\x60\0\x17", uintValue(0), "\x40", "\x40", $symbols, "\x40", $properties];
frame($socket, 0, described(0x10, $open));
$handles = []; $scheduled = null; $transferred = false; $deadline = microtime(true) + 25;
while (microtime(true) < $deadline) {
    $read = [$socket]; $write = $except = [];
    if (stream_select($read, $write, $except, 0, 100000) === false) break;
    if ($scheduled !== null && microtime(true) >= $scheduled[0]) {
        list(, $channel, $handle) = $scheduled; $scheduled = null;
        frame($socket, $channel, described(0x13, [uintValue(1), uintValue(50), uintValue(1), uintValue(70), uintValue($handle), uintValue(0), uintValue(3), uintValue(0), "\x42", "\x42", $properties]));
    }
    if (!$read) continue;
    list($channel, $body) = readFrame($socket);
    if ($body === '') continue;
    $p = 0; if (ord($body[$p++]) !== 0) exit(2); $code = atom($body, $p);
    $list = ord($body[$p++]);
    if ($list === 0xc0) $p += 2; elseif ($list === 0xd0) $p += 8; elseif ($list !== 0x45) exit(2);
    if ($code === 0x11) {
        frame($socket, $channel + 7, described(0x11, ["\x60" . pack('n', $channel), uintValue(1), uintValue(50), uintValue(70), uintValue(100), "\x40", "\x40", $properties]));
    } elseif ($code === 0x12) {
        $name = atom($body, $p); $handle = atom($body, $p); $role = atom($body, $p);
        $remote = $handle + 19; $handles[$channel][$handle] = $remote;
        $source = described(0x28, [textValue('wire-source'), uintValue(0), textValue('never', true), uintValue(0), "\x42", $properties, textValue('move', true), $properties]);
        $target = described(0x29, [textValue('wire-target'), uintValue(0)]);
        frame($socket, $channel + 7, described(0x12, [textValue($name), uintValue($remote), $role ? "\x42" : "\x41", "\x50\0", "\x50\0", $source, $target, "\x40", "\x42", uintValue(0), "\x80" . str_repeat("\xff", 8), $symbols, "\x40", $properties]));
        frame($socket, $channel + 7, described(0x13, [uintValue(1), uintValue(50), uintValue(1), uintValue(70), uintValue($remote), uintValue(0), uintValue(0)]));
        $scheduled = [microtime(true) + 0.5, $channel + 7, $remote];
    } elseif ($code === 0x13 && $mode === 'message-format' && !$transferred) {
        $remote = reset($handles[$channel]);
        frame($socket,$channel+7,described(0x14,[uintValue($remote),uintValue(0),"\xa0\x03\0\xffT",uintValue(1),"\x42"])."\x00\x53\x75\xa0\x01x");
        $transferred=true;
    } elseif ($code === 0x15 && $mode === 'message-format') {
        echo strpos($body,"\x00\x53\x25")!==false ? "REJECTED\n":"UNEXPECTED\n";flush();
    } elseif ($code === 0x16) {
        $handle = atom($body, $p);
        $error = described(0x1d, [textValue('amqp:not-allowed', true), textValue('wire-close'), $properties]);
        frame($socket, $channel + 7, described(0x16, [uintValue($handles[$channel][$handle]), "\x41", $error]));
    } elseif ($code === 0x17) frame($socket, $channel + 7, described(0x17, []));
    elseif ($code === 0x18) { frame($socket, 0, described(0x18, [])); break; }
}
fclose($socket);
