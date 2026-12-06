<?php
// Изолированный HTTP-партнёр проверяет wire-контракт без зависимости от расширения JSON.
$tls = $argv[1] ?? '';
$options = $tls ? ['ssl' => ['local_cert' => $tls . '/server.crt', 'local_pk' => $tls . '/server.key', 'verify_peer' => false]] : [];
$server = stream_socket_server(($tls ? 'tls' : 'tcp') . '://127.0.0.1:0', $errno, $error, STREAM_SERVER_BIND | STREAM_SERVER_LISTEN, stream_context_create($options));
if (!$server) exit(1);
$name = stream_socket_get_name($server, false); echo substr($name, strrpos($name, ':') + 1), "\n"; flush();
while ($client = @stream_socket_accept($server, 30)) {
    stream_set_timeout($client, 3);
    $request = fgets($client); $headers = ''; $length = 0;
    while (($line = fgets($client)) !== false && $line !== "\r\n") { $headers .= $line; if (stripos($line, 'Content-Length:') === 0) $length = (int) substr($line, 15); }
    $body = ''; while (strlen($body) < $length && !feof($client)) $body .= fread($client, $length - strlen($body));
    $path = explode(' ', $request)[1]; $status = 200; $extra = ''; $response = '{}'; $declared = null; $delayBody = false;
    if (strpos($headers, "Authorization: Basic dXNlcjpzZWNyZXQ=") === false && strpos($headers, "Authorization: Bearer synthetic-token") === false && strpos($path, '/auth') === 0) $status = 403;
    elseif (strpos($path, '/jolokia') === 0) {
        if (strpos($request, 'POST ') !== 0 || !preg_match('/"type":"(list|read|search)"/', $body)) $status = 405;
        elseif (strpos($body, '"type":"search"') !== false) $response = '{"status":200,"value":["test:type=Broker","test:type=Queue,name=a","test:type=Queue,name=b"]}';
        elseif (strpos($body, '"type":"list"') !== false) $response = strpos($body, '"path"') === false
            ? '{"status":200,"value":{"test":{"type=Broker":{"attr":{"Count":{"type":"long","rw":false}}}}}}'
            : '{"status":200,"value":{"Count":{"type":"long","rw":false},"Empty":{"type":"java.lang.String","rw":false},"Denied":{"type":"long","rw":false}}}';
        elseif (strpos($body, '"attribute":"Denied"') !== false) $response = '{"status":403,"error":"secret must never escape"}';
        elseif (strpos($body, '"attribute":"Unknown"') !== false) $response = '{"status":404}';
        elseif (strpos($body, '"attribute":"Empty"') !== false) $response = '{"status":200,"value":""}';
        else $response = '{"status":200,"value":18446744073709551615}';
    } elseif (strpos($path, '/service/metadata') === 0) $response = '{"Queue":{"attributes":{"name":{"type":"String"},"queueDepthMessages":{"type":"Long"}},"operations":{"delete":{"returnType":"void"}}}}';
    elseif (strpos($path, '/api/latest/queue') === 0) $response = '[{"name":"a","queueDepthMessages":18446744073709551615,"empty":"","nil":null,"unknown":{"specific":true}},{"name":"b"},{"name":"c"}]';
    elseif (strpos($path, '/subscriptions/') === 0) {
        if (strpos($headers, 'Authorization: Bearer synthetic-token') === false) $status = 403;
        elseif (strpos($path, 'Microsoft.Insights/metricDefinitions') !== false) $response = '{"value":[{"name":{"value":"ActiveMessages"},"unit":"Count","dimensions":[]}]}';
        elseif (strpos($path, 'Microsoft.Insights/metrics') !== false) $response = '{"value":[{"name":{"value":"ActiveMessages"},"unit":"Count","timeseries":[{"data":[{"total":12.00}]}]}]}';
        elseif (strpos($path, '/providers/Microsoft.ServiceBus?') !== false) $response = '{"namespace":"Microsoft.ServiceBus","resourceTypes":[{"resourceType":"namespaces/queues","apiVersions":["2024-01-01"]}]}';
        elseif (strpos($path, 'evil') !== false) $response = '{"value":[],"nextLink":"http://attacker.invalid/steal"}';
        elseif (strpos($path, 'page=2') !== false) $response = '{"value":[{"name":"third"}]}';
        elseif (strpos($path, '/queues/q?') !== false || strpos($path, '/rules/r?') !== false || strpos($path, '/subscriptions/s?') !== false || strpos($path, '/topics/t?') !== false) $response = '{"name":"q","properties":{"lockDuration":"PT1M","maxDeliveryCount":10,"deadLetteringOnMessageExpiration":true,"countDetails":{"activeMessageCount":18446744073709551615},"vendorNew":null}}';
        else {
            preg_match('/Host: ([^\r\n]+)/i', $headers, $host);
            $next = 'http://' . $host[1] . '/subscriptions/sub/resourceGroups/rg/providers/Microsoft.ServiceBus/namespaces?page=2&api-version=2024-01-01';
            $response = '{"value":[{"name":"first"},{"name":"second"}],"nextLink":"' . $next . '"}';
        }
    } elseif (strpos($path, '/api/latest/') === 0) {
        $mode = substr(explode('?', $path)[0], strlen('/api/latest/'));
        $cases = ['exact' => '{"large":18446744073709551615,"decimal":-0.12300e+900,"zero":-0,"nil":null,"empty":"","list":[],"object":{},"bool":false,"unicode":"\ud83d\ude80","0":"numeric key","a/b":{"~":1}}',
            'duplicate' => '{"x":1,"x":2}', 'utf8' => "{\"x\":\"\xff\"}", 'surrogate' => '"\ud800"', 'trailing' => '{}x', 'badnum' => '01', 'emptybody' => '', 'truncated' => '{"x":', 'oversize' => '"' . str_repeat('x', 10000) . '"', 'depth' => str_repeat('[', 40) . str_repeat(']', 40), 'nodes' => '[' . str_repeat('0,', 65536) . '0]'];
        $response = $cases[$mode] ?? '{}';
        if (preg_match('/^[0-9]+$/D', $mode)) $status = (int) $mode;
        if ($mode === 'redirect') { $status = 302; $extra = "Location: http://attacker.invalid/credentials\r\n"; }
        if ($mode === 'timeout') $delayBody = true;
        if ($mode === 'short') { $response = '{}'; $declared = 999; }
    }
    $wire="HTTP/1.1 $status Test\r\nContent-Type: application/json\r\nConnection: close\r\n" . $extra . 'Content-Length: ' . ($declared ?? strlen($response)) . "\r\n\r\n" . ($delayBody ? '' : $response);
    // Поток может принять только часть большого ответа даже в блокирующем режиме.
    $offset=0;
    while ($offset<strlen($wire)) { $written=@fwrite($client,substr($wire,$offset)); if (!$written) break; $offset+=$written; }
    // Задержка тела проверяет timed_out открытого потока без погрешности таймера открытия Windows.
    if ($delayBody) { usleep(300000); @fwrite($client,$response); }
    fclose($client);
}
