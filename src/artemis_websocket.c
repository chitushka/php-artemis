#include "artemis_core.h"
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4146 4244 4267)
#endif
#include "main/php_streams.h"
#include "main/php_network.h"
#include "ext/standard/base64.h"
#include "ext/standard/sha1.h"
#if PHP_VERSION_ID >= 80400
#include "ext/random/php_random_csprng.h"
#elif PHP_VERSION_ID >= 80200
#include "ext/random/php_random.h"
#else
#include "ext/standard/php_random.h"
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <proton/connection_driver.h>

/* Буферы ограничены независимо от объявленной удалённым сервером длины кадра. */
struct art_websocket {
    pn_connection_driver_t driver;
    php_stream *stream;
    php_socket_t socket;
    unsigned char input[32768], output[16392], header[10], control[125], pong[125];
    size_t input_length, input_offset, output_length, output_offset;
    size_t header_length, header_needed, control_length, pong_length;
    uint64_t remaining;
    unsigned opcode;
    bool initialized, fragmented, final, pong_pending, handshake, close_received;
};

/* PHP streams публикует согласованный протокол и шифр после проверенного TLS handshake. */
bool art_websocket_security(art_object *c, zval *crypto)
{
    art_websocket *ws = c->as.connection->websocket;
    zval metadata, *value;
    array_init(crypto);
    if (!ws || !ws->stream) return false;
    array_init(&metadata);
    if (php_stream_populate_meta_data(ws->stream, &metadata) &&
        (value = zend_hash_str_find(Z_ARRVAL(metadata), "crypto", sizeof("crypto") - 1)) && Z_TYPE_P(value) == IS_ARRAY) {
        zval_ptr_dtor(crypto); ZVAL_COPY(crypto, value); zval_ptr_dtor(&metadata); return true;
    }
    zval_ptr_dtor(&metadata); return false;
}

static void art_ws_failure(art_object *c, const char *condition, const char *message)
{
    art_websocket *ws = c->as.connection->websocket;
    pn_condition_t *error = pn_transport_condition(ws->driver.transport);
    (void) pn_condition_set_name(error, condition);
    (void) pn_condition_set_description(error, message);
    art_condition(c, error, message);
}

/* Ошибки PHP streams становятся исключениями расширения без предупреждений в выводе приложения. */
static ssize_t art_ws_io(php_stream *stream, char *bytes, size_t size, bool write)
{
    zend_error_handling handling;
    ssize_t result;
    int reporting = EG(error_reporting);
    zend_replace_error_handling(EH_THROW, art_connection_error_ce, &handling);
    EG(error_reporting) &= ~E_NOTICE;
    result = write ? php_stream_write(stream, bytes, size) : php_stream_read(stream, bytes, size);
    EG(error_reporting) = reporting;
    zend_restore_error_handling(&handling);
    return result;
}

static bool art_ws_equal(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned x = (unsigned char) *a++, y = (unsigned char) *b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return false;
    }
    return *a == *b;
}

static bool art_ws_connection_token(char *value)
{
    char *cursor = value;
    while (*cursor) {
        char *begin = cursor, *end;
        while (*cursor && *cursor != ',') cursor++;
        end = cursor;
        if (*cursor) cursor++;
        while (begin < end && (*begin == ' ' || *begin == '\t')) begin++;
        while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) end--;
        *end = '\0';
        if (art_ws_equal(begin, "upgrade")) return true;
    }
    return false;
}

/* Ответ Upgrade проверяется целиком: accept, подпротокол и отсутствие расширений сжатия. */
static bool art_ws_headers(char *response, const char *accept)
{
    bool upgrade = false, connection = false, accepted = false, protocol = false;
    char *line = strstr(response, "\r\n");
    if (!line || strncmp(response, "HTTP/1.1 101", 12) != 0 || (response[12] != ' ' && response[12] != '\r')) return false;
    line += 2;
    while (*line && strncmp(line, "\r\n", 2) != 0) {
        char *end = strstr(line, "\r\n"), *colon, *value, *trim;
        if (!end) return false;
        *end = '\0'; colon = strchr(line, ':');
        if (!colon || colon == line) return false;
        *colon = '\0'; value = colon + 1;
        while (*value == ' ' || *value == '\t') value++;
        trim = end;
        while (trim > value && (trim[-1] == ' ' || trim[-1] == '\t')) *--trim = '\0';
        if (art_ws_equal(line, "upgrade")) { if (upgrade || !art_ws_equal(value, "websocket")) return false; upgrade = true; }
        else if (art_ws_equal(line, "connection")) { if (!art_ws_connection_token(value)) return false; connection = true; }
        else if (art_ws_equal(line, "sec-websocket-accept")) { if (accepted || strcmp(value, accept) != 0) return false; accepted = true; }
        else if (art_ws_equal(line, "sec-websocket-protocol")) { if (protocol || strcmp(value, "amqp") != 0) return false; protocol = true; }
        else if (art_ws_equal(line, "sec-websocket-extensions")) return false;
        line = end + 2;
    }
    return upgrade && connection && accepted && protocol;
}

static void art_ws_context_string(php_stream_context *context, const char *name, const char *text)
{
    zval value;
    if (!text) return;
    ZVAL_STRING(&value, text);
    php_stream_context_set_option(context, "ssl", name, &value);
    zval_ptr_dtor(&value);
}

/* TLS находится снаружи WebSocket; AMQP-драйвер получает только расшифрованные бинарные данные. */
bool art_websocket_connect(art_object *c, const char *host, zend_long port, pn_transport_t *transport)
{
    art_websocket *ws = ecalloc(1, sizeof(*ws));
    php_stream_context *context;
    zend_string *url, *key, *accept, *request, *error = NULL;
    unsigned char random[16], digest[20];
    PHP_SHA1_CTX sha;
    struct timeval timeout;
    zval value;
    zend_error_handling handling;
    char response[16385];
    size_t sent = 0, received = 0, i;
    uint64_t started = (uint64_t) pn_proactor_now_64();
    bool tls = art_option_bool(c, "tls"), ok = false;
    const char *peer = art_option_string(c, "peerName");
    c->as.connection->websocket = ws;
    if (pn_connection_driver_init(&ws->driver, c->as.connection->connection, transport) != 0) {
        c->as.connection->connection = NULL;
        art_throw("Не удалось выделить драйвер WebSocket"); return false;
    }
    ws->initialized = true; ws->header_needed = 2;
    for (i = 0; host[i]; i++) if ((unsigned char) host[i] < 0x21 || (unsigned char) host[i] > 0x7e) {
        art_throw("WebSocket требует ASCII host без пробелов и управляющих символов"); return false;
    }
    context = php_stream_context_alloc();
    ZVAL_TRUE(&value); php_stream_context_set_option(context, "ssl", "verify_peer", &value);
    php_stream_context_set_option(context, "ssl", "verify_peer_name", &value);
    ZVAL_FALSE(&value); php_stream_context_set_option(context, "ssl", "allow_self_signed", &value);
    art_ws_context_string(context, "peer_name", peer ? peer : host);
    art_ws_context_string(context, "cafile", art_option_string(c, "caFile"));
    art_ws_context_string(context, "local_cert", art_option_string(c, "certFile"));
    art_ws_context_string(context, "local_pk", art_option_string(c, "keyFile"));
    art_ws_context_string(context, "passphrase", art_option_string(c, "keyPassword"));
    url = zend_strpprintf(0, strchr(host, ':') ? "%s://[%s]:%ld" : "%s://%s:%ld", tls ? "tls" : "tcp", host, (long) port);
    timeout.tv_sec = (long) (c->as.connection->timeout / 1000);
    timeout.tv_usec = (long) (c->as.connection->timeout % 1000) * 1000;
    zend_replace_error_handling(EH_THROW, art_connection_error_ce, &handling);
    ws->stream = php_stream_xport_create(ZSTR_VAL(url), ZSTR_LEN(url), 0, STREAM_XPORT_CLIENT | STREAM_XPORT_CONNECT,
        NULL, &timeout, context, &error, NULL);
    zend_restore_error_handling(&handling);
    zend_string_release(url); zend_list_delete(context->res);
    if (error) zend_string_release(error);
    if (!ws->stream || EG(exception)) {
        if (EG(exception)) zend_clear_exception();
        art_raise(art_connection_error_ce, tls ? "Не удалось установить проверенный TLS WebSocket; требуется PHP OpenSSL" : "Не удалось подключить WebSocket TCP", tls ? "tls" : "open", tls ? "websocket:tls" : "proton:io", 0, false);
        return false;
    }
    if (php_stream_cast(ws->stream, PHP_STREAM_AS_FD_FOR_SELECT | PHP_STREAM_CAST_INTERNAL, (void *) &ws->socket, 0) != SUCCESS ||
        php_stream_set_option(ws->stream, PHP_STREAM_OPTION_BLOCKING, 0, NULL) < 0) {
        art_throw("WebSocket stream не поддерживает неблокирующий socket"); return false;
    }
    if (php_random_bytes_silent(random, sizeof(random)) != SUCCESS) { art_throw("Не удалось получить случайный ключ WebSocket"); return false; }
    key = php_base64_encode(random, sizeof(random));
    PHP_SHA1Init(&sha); PHP_SHA1Update(&sha, (unsigned char *) ZSTR_VAL(key), ZSTR_LEN(key));
    PHP_SHA1Update(&sha, (const unsigned char *) "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", 36); PHP_SHA1Final(digest, &sha);
    accept = php_base64_encode(digest, sizeof(digest));
    request = zend_strpprintf(0, "GET %s HTTP/1.1\r\nHost: %s%s%s:%ld\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: amqp\r\n\r\n",
        art_option_string(c, "webSocketPath"), strchr(host, ':') ? "[" : "", host, strchr(host, ':') ? "]" : "", (long) port, ZSTR_VAL(key));
    while ((uint64_t) pn_proactor_now_64() - started < (uint64_t) c->as.connection->timeout) {
        ssize_t amount;
        if (sent < ZSTR_LEN(request)) {
            amount = art_ws_io(ws->stream, ZSTR_VAL(request) + sent, ZSTR_LEN(request) - sent, true);
            if (amount < 0 || EG(exception)) break;
            sent += (size_t) amount;
        } else {
            amount = art_ws_io(ws->stream, response + received, 1, false);
            if (amount < 0 || EG(exception) || php_stream_eof(ws->stream)) break;
            received += (size_t) amount;
            if (received >= 4 && memcmp(response + received - 4, "\r\n\r\n", 4) == 0) {
                response[received] = '\0'; ok = art_ws_headers(response, ZSTR_VAL(accept)); break;
            }
            if (received == sizeof(response) - 1) break;
        }
        if (amount == 0) (void) php_pollfd_for_ms(ws->socket, sent < ZSTR_LEN(request) ? POLLOUT : PHP_POLLREADABLE, 1);
    }
    zend_string_release(request); zend_string_release(accept); zend_string_release(key);
    if (!ok) {
        if (EG(exception)) zend_clear_exception();
        art_raise(art_connection_error_ce, "WebSocket Upgrade не подтверждён или нарушен подпротокол amqp", "websocket", "websocket:upgrade", 0, false);
    }
    ws->handshake = ok;
    return ok;
}

/* Клиент маскирует каждый кадр новым случайным ключом, в том числе pong. */
static bool art_ws_frame(art_websocket *ws, const char *payload, size_t length, unsigned opcode)
{
    unsigned char mask[4];
    size_t offset = 2, i;
    if (length > 16384 || php_random_bytes_silent(mask, sizeof(mask)) != SUCCESS) return false;
    ws->output[0] = (unsigned char) (0x80u | opcode);
    if (length < 126) ws->output[1] = (unsigned char) (0x80u | length);
    else { ws->output[1] = 0xfe; ws->output[2] = (unsigned char) (length >> 8); ws->output[3] = (unsigned char) length; offset = 4; }
    memcpy(ws->output + offset, mask, 4); offset += 4;
    for (i = 0; i < length; i++) ws->output[offset + i] = (unsigned char) payload[i] ^ mask[i % 4];
    ws->output_offset = 0; ws->output_length = offset + length;
    return true;
}

static bool art_ws_header(art_websocket *ws)
{
    unsigned length = ws->header[1] & 0x7fu, opcode = ws->header[0] & 0x0fu;
    size_t i;
    bool final = (ws->header[0] & 0x80u) != 0;
    if ((ws->header[0] & 0x70u) || (ws->header[1] & 0x80u)) return false;
    ws->remaining = length;
    if (length >= 126) {
        ws->remaining = 0;
        for (i = 2; i < ws->header_needed; i++) ws->remaining = (ws->remaining << 8) | ws->header[i];
        if ((length == 126 && ws->remaining < 126) || (length == 127 && (ws->remaining < 65536 || (ws->header[2] & 0x80u)))) return false;
    }
    if (ws->remaining > ART_MAX_MESSAGE) return false;
    if (opcode >= 8) {
        if (!final || ws->remaining > 125 || (opcode != 8 && opcode != 9 && opcode != 10) || (opcode == 8 && ws->remaining == 1)) return false;
    } else {
        if ((opcode != 0 && opcode != 2) || (opcode == 0 && !ws->fragmented) || (opcode == 2 && ws->fragmented)) return false;
        ws->fragmented = !final;
    }
    ws->opcode = opcode; ws->final = final; ws->control_length = 0;
    return true;
}

/* Входные фрагменты передаются Proton по мере чтения; большой кадр не требует большого буфера. */
static bool art_ws_consume(art_websocket *ws)
{
    while (ws->input_offset < ws->input_length || (ws->header_length == ws->header_needed && ws->remaining == 0)) {
        if (ws->header_length < ws->header_needed) {
            ws->header[ws->header_length++] = ws->input[ws->input_offset++];
            if (ws->header_length == 2) {
                unsigned code = ws->header[1] & 0x7fu;
                ws->header_needed = code == 126 ? 4 : code == 127 ? 10 : 2;
            }
            if (ws->header_length != ws->header_needed) continue;
            if (!art_ws_header(ws)) return false;
        }
        if (ws->remaining > 0) {
            size_t available = ws->input_length - ws->input_offset;
            if (!available) break;
            if ((uint64_t) available > ws->remaining) available = (size_t) ws->remaining;
            if (ws->opcode >= 8) {
                memcpy(ws->control + ws->control_length, ws->input + ws->input_offset, available);
                ws->control_length += available;
            } else {
                pn_rwbytes_t bytes = pn_connection_driver_read_buffer(&ws->driver);
                if (!bytes.size) break;
                if (available > bytes.size) available = bytes.size;
                memcpy(bytes.start, ws->input + ws->input_offset, available);
                pn_connection_driver_read_done(&ws->driver, available);
            }
            ws->input_offset += available; ws->remaining -= available;
        }
        if (ws->remaining == 0) {
            if (ws->opcode == 8) {
                if (ws->control_length >= 2) {
                    unsigned code = ((unsigned) ws->control[0] << 8) | ws->control[1];
                    if (!((code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006) ||
                        (code >= 3000 && code <= 4999)) ||
                        !art_utf8_validate((char *) ws->control + 2, ws->control_length - 2)) return false;
                }
                ws->close_received = true;
                if (!art_ws_frame(ws, (char *) ws->control, ws->control_length, 8)) return false;
                pn_connection_driver_read_close(&ws->driver);
                ws->header_length = 0; ws->header_needed = 2;
                return true;
            }
            if (ws->opcode == 9) {
                /* RFC 6455 разрешает ответить только на последний ещё не обработанный ping. */
                memcpy(ws->pong, ws->control, ws->control_length);
                ws->pong_length = ws->control_length; ws->pong_pending = true;
            }
            ws->header_length = 0; ws->header_needed = 2;
        }
    }
    if (ws->input_offset == ws->input_length) ws->input_offset = ws->input_length = 0;
    return true;
}

/* Каждый проход ограничен 64 пакетами; poll(0) не ждёт готовности сокета. */
int art_websocket_pump(art_object *c, art_wait *w, zend_long timeout)
{
    art_websocket *ws = c->as.connection->websocket;
    uint64_t started = (uint64_t) pn_proactor_now_64();
    unsigned loops = 0;
    int result = 0;
    do {
        pn_event_t *event;
        pn_bytes_t outgoing;
        ssize_t amount;
        while ((event = pn_connection_driver_next_event(&ws->driver)) != NULL) art_network_event(c, w, event);
        result = art_progress(c, w);
        if (result != 0 || EG(exception)) break;
        (void) pn_transport_tick(ws->driver.transport, (pn_timestamp_t) pn_proactor_now_64());
        if (!art_ws_consume(ws)) { art_ws_failure(c, "websocket:frame", "Некорректный или слишком большой кадр WebSocket"); continue; }
        /* AMQP CLOSE из уже прочитанных байтов обрабатывается раньше следующего socket read. */
        while ((event = pn_connection_driver_next_event(&ws->driver)) != NULL) art_network_event(c, w, event);
        result = art_progress(c, w);
        if (result != 0 || EG(exception)) break;
        if (ws->output_offset == ws->output_length) {
            outgoing = pn_connection_driver_write_buffer(&ws->driver);
            if (ws->pong_pending) {
                if (!art_ws_frame(ws, (char *) ws->pong, ws->pong_length, 10)) { art_ws_failure(c, "websocket:random", "Не удалось маскировать pong"); continue; }
                ws->pong_pending = false;
            } else if (outgoing.size) {
                size_t size = outgoing.size > 16384 ? 16384 : outgoing.size;
                if (!art_ws_frame(ws, outgoing.start, size, 2)) { art_ws_failure(c, "websocket:random", "Не удалось маскировать кадр"); continue; }
                pn_connection_driver_write_done(&ws->driver, size);
            }
        }
        if (ws->output_offset < ws->output_length) {
            amount = art_ws_io(ws->stream, (char *) ws->output + ws->output_offset, ws->output_length - ws->output_offset, true);
            if (amount < 0 || EG(exception)) { art_ws_failure(c, "proton:io", "Ошибка записи WebSocket"); result = -1; break; }
            ws->output_offset += (size_t) amount;
        }
        if (!ws->input_length) {
            amount = art_ws_io(ws->stream, (char *) ws->input, sizeof(ws->input), false);
            if (amount < 0 || EG(exception)) { art_ws_failure(c, "proton:io", "Ошибка чтения WebSocket"); result = -1; break; }
            ws->input_length = (size_t) amount;
            if (amount > 0) w->activity = true;
            else if (php_stream_eof(ws->stream)) { pn_connection_driver_read_close(&ws->driver); }
        }
        if (timeout > 0 && !ws->input_length && ws->output_offset == ws->output_length)
            (void) php_pollfd_for_ms(ws->socket, PHP_POLLREADABLE, 1);
    } while (timeout == 0 ? ++loops < 64 : (uint64_t) pn_proactor_now_64() - started < (uint64_t) timeout);
    if (result < 0 && !EG(exception)) art_raise(art_connection_error_ce, art_error_text(c),
        w->kind == ART_SEND ? "send" : w->kind == ART_BATCH ? "sendBatch" : w->kind == ART_RECEIVE ? "receive" : w->kind == ART_CLOSE ? "close" : w->kind == ART_POLL ? "poll" : "open",
        c->condition ? ZSTR_VAL(c->condition) : NULL, 0,
        (w->kind == ART_SEND && (w->delivery || w->unknown)) || (w->kind == ART_BATCH && (w->active || w->unknown)));
    return result;
}

/* После AMQP CLOSE клиент завершает WebSocket; ожидание ответа ограничено 100 мс. */
void art_websocket_finish(art_object *c)
{
    art_websocket *ws = c->as.connection->websocket;
    uint64_t started = (uint64_t) pn_proactor_now_64();
    if (!ws || !ws->handshake || EG(exception)) return;
    if (!ws->close_received && !art_ws_frame(ws, "\x03\xe8", 2, 8)) return;
    do {
        ssize_t amount;
        if (ws->output_offset < ws->output_length) {
            amount = art_ws_io(ws->stream, (char *) ws->output + ws->output_offset, ws->output_length - ws->output_offset, true);
            if (amount < 0 || EG(exception)) break;
            ws->output_offset += (size_t) amount;
        }
        if (ws->output_offset == ws->output_length) {
            if (ws->close_received) break;
            if (!ws->input_length) {
                amount = art_ws_io(ws->stream, (char *) ws->input, sizeof(ws->input), false);
                if (amount < 0 || EG(exception)) break;
                ws->input_length = (size_t) amount;
            }
            if (!art_ws_consume(ws) || ws->close_received || php_stream_eof(ws->stream)) break;
        }
        (void) php_pollfd_for_ms(ws->socket, ws->output_offset < ws->output_length ? POLLOUT : PHP_POLLREADABLE, 1);
    } while ((uint64_t) pn_proactor_now_64() - started < 100);
    if (EG(exception)) zend_clear_exception();
}

void art_websocket_free(art_object *c)
{
    art_websocket *ws = c->as.connection->websocket;
    if (!ws) return;
    if (ws->stream) php_stream_close(ws->stream);
    if (ws->initialized) pn_connection_driver_destroy(&ws->driver);
    c->as.connection->connection = NULL; c->as.connection->websocket = NULL;
    efree(ws);
}
