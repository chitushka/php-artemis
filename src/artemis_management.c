#include "artemis_management.h"
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4146 4244 4267)
#endif
#include "main/php_streams.h"
#include "ext/standard/url.h"
#include "ext/standard/base64.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

typedef struct {
    zval *options;
    const char *provider, *endpoint, *resource;
    uint64_t started;
    zend_long timeout;
    size_t max_bytes, remaining_bytes, remaining_nodes;
} art_management_call;

static zval *art_m_option(art_management_call *c, const char *key)
{
    return zend_hash_str_find(Z_ARRVAL_P(c->options), key, strlen(key));
}
static const char *art_m_string(art_management_call *c, const char *key, const char *fallback)
{
    zval *value = art_m_option(c, key); return value ? Z_STRVAL_P(value) : fallback;
}
static bool art_m_clean(zend_string *text)
{
    size_t i;
    for (i = 0; i < ZSTR_LEN(text); i++) if ((unsigned char) ZSTR_VAL(text)[i] < 32 || (unsigned char) ZSTR_VAL(text)[i] == 127) return false;
    return true;
}
static void art_m_result(art_management_call *c, zval *result, const char *status, int http, zval *data)
{
    array_init(result); add_assoc_string(result, "status", status); add_assoc_string(result, "provider", c->provider);
    add_assoc_string(result, "source", c->endpoint); add_assoc_long(result, "httpStatus", http);
    add_assoc_string(result, "resource", c->resource);
    add_assoc_bool(result, "partial", false); add_assoc_null(result, "nextCursor");
    if (data) add_assoc_zval(result, "data", data); else add_assoc_null(result, "data");
}
static const char *art_m_status(int status)
{
    if (status >= 200 && status < 300) return "ok";
    if (status == 401 || status == 403) return "forbidden";
    if (status == 404) return "missing";
    if (status == 405 || status == 501) return "unsupported";
    if (status == 429 || status >= 500) return "unavailable";
    return "invalid_response";
}
static bool art_m_ok(zval *result)
{
    zval *status = zend_hash_str_find(Z_ARRVAL_P(result), "status", 6);
    return status && Z_TYPE_P(status) == IS_STRING && zend_string_equals_literal(Z_STR_P(status), "ok");
}
static zval *art_m_data(zval *result)
{
    return zend_hash_str_find(Z_ARRVAL_P(result), "data", 4);
}
static void art_m_context(php_stream_context *context, const char *wrapper, const char *key, const char *text)
{
    zval value; ZVAL_STRING(&value, text); php_stream_context_set_option(context, wrapper, key, &value); zval_ptr_dtor(&value);
}
static bool art_m_path(const char *path)
{
    const unsigned char *p = (const unsigned char *) path;
    smart_str decoded = {0}; bool valid = true;
    if (strlen(path) > 16384) return false;
    while (*p) {
        unsigned ch = *p++;
        if (ch == '%') {
            int a, b;
            if (!p[0] || !p[1] || (a = art_hex(p[0])) < 0 || (b = art_hex(p[1])) < 0) { valid = false; break; }
            ch = (unsigned) ((a << 4) | b); p += 2;
        }
        if (ch < 32 || ch == 127 || ch == '\\' || ch == '#' || ch == '?' || ch == ':' || ch == '%') { valid = false; break; }
        smart_str_appendc(&decoded, (char) ch);
    }
    smart_str_0(&decoded);
    if (valid && decoded.s) {
        const char *begin = ZSTR_VAL(decoded.s), *part = begin;
        for (;;) {
            if (*begin == '/' || *begin == '\0') {
                size_t length = (size_t) (begin - part);
                if ((length == 1 && part[0] == '.') || (length == 2 && part[0] == '.' && part[1] == '.')) valid = false;
                if (!*begin) break;
                part = begin + 1;
            }
            begin++;
        }
    }
    smart_str_free(&decoded); return valid;
}

/* Все сбои обёртки подавляются до возврата: URL, заголовки и тело ошибки не попадают в диагностику. */
static void art_m_http(art_management_call *c, const char *url, zend_string *body, zval *result)
{
    php_stream_context *context = NULL;
    php_stream *stream = NULL;
    zend_error_handling handling;
    smart_str headers = {0}, bytes = {0};
    zval setting, token_value, *token = art_m_option(c, "token"), *provider = art_m_option(c, "tokenProvider");
    int status = 0; const char *failure = NULL;
    size_t content_length = 0; bool has_length = false;
    uint64_t elapsed = (uint64_t) pn_proactor_now_64() - c->started;
    ZVAL_UNDEF(&token_value);
    if (elapsed >= (uint64_t) c->timeout) { art_m_result(c, result, "timeout", 0, NULL); return; }
    if (provider) {
        if (call_user_function(EG(function_table), NULL, provider, &token_value, 0, NULL) != SUCCESS || EG(exception)) {
            if (!Z_ISUNDEF(token_value)) zval_ptr_dtor(&token_value);
            art_m_result(c, result, "unavailable", 0, NULL); return;
        }
        token = &token_value;
        if (Z_TYPE_P(token) != IS_STRING || !art_m_clean(Z_STR_P(token)) || Z_STRLEN_P(token) > 65536) {
            zval_ptr_dtor(&token_value); art_throw("Поставщик токена должен вернуть строку без управляющих символов");
            art_m_result(c, result, "unavailable", 0, NULL); return;
        }
    }
    elapsed = (uint64_t) pn_proactor_now_64() - c->started;
    if (elapsed >= (uint64_t) c->timeout) {
        if (!Z_ISUNDEF(token_value)) zval_ptr_dtor(&token_value);
        art_m_result(c, result, "timeout", 0, NULL); return;
    }
    context = php_stream_context_alloc();
    smart_str_appends(&headers, "Accept: application/json\r\nConnection: close\r\n");
    if (art_m_option(c, "origin")) { smart_str_appends(&headers, "Origin: "); smart_str_appends(&headers, art_m_string(c, "origin", "")); smart_str_appends(&headers, "\r\n"); }
    if (body) smart_str_appends(&headers, "Content-Type: application/json\r\n");
    if (token) {
        smart_str_appends(&headers, "Authorization: Bearer "); smart_str_append(&headers, Z_STR_P(token)); smart_str_appends(&headers, "\r\n");
    } else if (*art_m_string(c, "username", "")) {
        zend_string *credentials = zend_strpprintf(0, "%s:%s", art_m_string(c, "username", ""), art_m_string(c, "password", ""));
        zend_string *encoded = php_base64_encode((const unsigned char *) ZSTR_VAL(credentials), ZSTR_LEN(credentials));
        smart_str_appends(&headers, "Authorization: Basic "); smart_str_append(&headers, encoded); smart_str_appends(&headers, "\r\n");
        zend_string_release(encoded); zend_string_release(credentials);
    }
    smart_str_0(&headers);
    art_m_context(context, "http", "method", body ? "POST" : "GET");
    art_m_context(context, "http", "header", ZSTR_VAL(headers.s));
    if (body) art_m_context(context, "http", "content", ZSTR_VAL(body));
    ZVAL_TRUE(&setting); php_stream_context_set_option(context, "http", "ignore_errors", &setting);
    ZVAL_LONG(&setting, 0); php_stream_context_set_option(context, "http", "follow_location", &setting);
    ZVAL_LONG(&setting, 1); php_stream_context_set_option(context, "http", "max_redirects", &setting);
    ZVAL_DOUBLE(&setting, 1.1); php_stream_context_set_option(context, "http", "protocol_version", &setting);
    ZVAL_DOUBLE(&setting, (double) (c->timeout - (zend_long) elapsed) / 1000.0); php_stream_context_set_option(context, "http", "timeout", &setting);
    ZVAL_TRUE(&setting); php_stream_context_set_option(context, "ssl", "verify_peer", &setting); php_stream_context_set_option(context, "ssl", "verify_peer_name", &setting);
    ZVAL_FALSE(&setting); php_stream_context_set_option(context, "ssl", "allow_self_signed", &setting);
    if (art_m_option(c, "caFile")) art_m_context(context, "ssl", "cafile", art_m_string(c, "caFile", ""));
    if (art_m_option(c, "peerName")) art_m_context(context, "ssl", "peer_name", art_m_string(c, "peerName", ""));
    zend_replace_error_handling(EH_THROW, art_connection_error_ce, &handling);
    stream = php_stream_open_wrapper_ex(url, "rb", 0, NULL, context);
    if (!stream || EG(exception)) { failure = "transport_error"; goto cleanup; }
    if (Z_TYPE(stream->wrapperdata) == IS_ARRAY) {
        zval *header;
        ZEND_HASH_FOREACH_VAL(Z_ARRVAL(stream->wrapperdata), header) {
            if (Z_TYPE_P(header) == IS_STRING && Z_STRLEN_P(header) >= 12 && memcmp(Z_STRVAL_P(header), "HTTP/", 5) == 0) {
                const char *space = strchr(Z_STRVAL_P(header), ' ');
                if (space && strlen(space) >= 4 && space[1] >= '0' && space[1] <= '9' && space[2] >= '0' && space[2] <= '9' && space[3] >= '0' && space[3] <= '9') status = (space[1] - '0') * 100 + (space[2] - '0') * 10 + space[3] - '0';
                has_length = false;
            } else if (Z_TYPE_P(header) == IS_STRING && Z_STRLEN_P(header) >= 15 && zend_binary_strcasecmp(Z_STRVAL_P(header), 15, "Content-Length:", 15) == 0) {
                const unsigned char *p = (const unsigned char *) Z_STRVAL_P(header) + 15; size_t length = 0;
                while (*p == ' ' || *p == '\t') p++;
                if (*p < '0' || *p > '9') { failure = "invalid_response"; break; }
                while (*p >= '0' && *p <= '9') {
                    if (length > (SIZE_MAX - (*p - '0')) / 10) { failure = "limit_exceeded"; break; }
                    length = length * 10 + (*p++ - '0');
                }
                while (*p == ' ' || *p == '\t') p++;
                if (failure) break;
                if (*p || (has_length && length != content_length)) { failure = "invalid_response"; break; }
                has_length = true; content_length = length;
            }
        } ZEND_HASH_FOREACH_END();
    }
    if (status < 200 || status >= 300) { failure = art_m_status(status); goto cleanup; }
    if (failure) goto cleanup;
    if (has_length && content_length > c->remaining_bytes) { failure = "limit_exceeded"; goto cleanup; }
    for (;;) {
        char buffer[8192]; ssize_t count;
        struct timeval timeout;
        elapsed = (uint64_t) pn_proactor_now_64() - c->started;
        if (elapsed >= (uint64_t) c->timeout) { failure = "timeout"; break; }
        timeout.tv_sec = (long) ((c->timeout - (zend_long) elapsed) / 1000);
        timeout.tv_usec = (long) ((c->timeout - (zend_long) elapsed) % 1000) * 1000;
        php_stream_set_option(stream, PHP_STREAM_OPTION_READ_TIMEOUT, 0, &timeout);
        count = php_stream_read(stream, buffer, sizeof(buffer));
        /* PHP может вернуть -1 при таймауте; metadata проверяется до общей ошибки чтения. */
        if (count <= 0) {
            zval meta, *timed;
            array_init(&meta); (void) php_stream_populate_meta_data(stream, &meta);
            timed = zend_hash_str_find(Z_ARRVAL(meta), "timed_out", sizeof("timed_out") - 1);
            if (timed && zend_is_true(timed)) failure = "timeout";
            else if (EG(exception) || count < 0 || !php_stream_eof(stream)) failure = "transport_error";
            zval_ptr_dtor(&meta); break;
        }
        if (EG(exception)) { failure = "transport_error"; break; }
        if ((size_t) count > c->remaining_bytes - (bytes.s ? ZSTR_LEN(bytes.s) : 0)) { failure = "limit_exceeded"; break; }
        smart_str_appendl(&bytes, buffer, (size_t) count);
    }
cleanup:
    if (stream) php_stream_close(stream);
    zend_restore_error_handling(&handling);
    if (EG(exception)) zend_clear_exception();
    if ((!failure || strcmp(failure, "transport_error") == 0) && (uint64_t) pn_proactor_now_64() - c->started >= (uint64_t) c->timeout) failure = "timeout";
    if (!failure && has_length && content_length != (bytes.s ? ZSTR_LEN(bytes.s) : 0)) failure = "invalid_response";
    if (!failure) {
        zval data;
        if (!art_management_json(bytes.s ? ZSTR_VAL(bytes.s) : "", bytes.s ? ZSTR_LEN(bytes.s) : 0, &data, &c->remaining_nodes)) {
            zval_ptr_dtor(&data); failure = c->remaining_nodes == 0 ? "limit_exceeded" : "invalid_response";
        } else art_m_result(c, result, "ok", status, &data);
    }
    if (failure) art_m_result(c, result, failure, status, NULL);
    if (bytes.s) c->remaining_bytes -= ZSTR_LEN(bytes.s);
    zend_list_delete(context->res); smart_str_free(&headers); smart_str_free(&bytes);
    if (!Z_ISUNDEF(token_value)) zval_ptr_dtor(&token_value);
}

static bool art_m_init_call(zval *self, art_management_call *c)
{
    zval *values = &ART_OBJ(self)->refs[ART_REF_PAYLOAD], *provider, *endpoint, *number;
    if (Z_ISUNDEF_P(values)) { art_throw("Management не инициализирован"); return false; }
    provider = zend_hash_str_find(Z_ARRVAL_P(values), "provider", 8); endpoint = zend_hash_str_find(Z_ARRVAL_P(values), "endpoint", 8);
    c->options = values; c->provider = Z_STRVAL_P(provider); c->endpoint = Z_STRVAL_P(endpoint); c->resource = "";
    c->started = (uint64_t) pn_proactor_now_64();
    number = art_m_option(c, "timeoutMs"); c->timeout = number ? Z_LVAL_P(number) : 5000;
    number = art_m_option(c, "maxResponseBytes"); c->max_bytes = number ? (size_t) Z_LVAL_P(number) : 8388608;
    c->remaining_bytes = c->max_bytes;
    number = art_m_option(c, "maxResponseNodes"); c->remaining_nodes = number ? (size_t) Z_LVAL_P(number) : 65536;
    return true;
}

/** Создаёт независимый клиент управления с проверяемым HTTPS endpoint и явными правами чтения. */
PHP_METHOD(Artemis_Management, __construct)
{
    zend_string *provider = NULL, *endpoint = NULL, *key;
    zval *options = NULL, values, *value;
    php_url *url = NULL;
    bool insecure = false;
    ZEND_PARSE_PARAMETERS_START(2, 3)
        Z_PARAM_STR(provider) Z_PARAM_STR(endpoint)
        Z_PARAM_OPTIONAL Z_PARAM_ARRAY(options)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!Z_ISUNDEF(ART_OBJ(ZEND_THIS)->refs[ART_REF_PAYLOAD])) { art_throw("Нельзя повторно инициализировать Management"); return; }
    if (!art_m_clean(provider) || !art_m_clean(endpoint) || ZSTR_LEN(endpoint) > 4096 || !ZSTR_LEN(provider)) { art_throw("Недопустимый провайдер или endpoint управления"); return; }
    array_init(&values);
    if (options) ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(options), key, value) {
        bool valid = false; zval copy; ZVAL_DEREF(value);
        if (!key) goto invalid;
        if (zend_string_equals_literal(key, "allowInsecureHttp")) { valid = Z_TYPE_P(value) == IS_TRUE || Z_TYPE_P(value) == IS_FALSE; insecure = Z_TYPE_P(value) == IS_TRUE; }
        else if (zend_string_equals_literal(key, "timeoutMs")) valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) > 0 && Z_LVAL_P(value) <= 60000;
        else if (zend_string_equals_literal(key, "maxResponseBytes")) valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) > 0 && Z_LVAL_P(value) <= 67108864;
        else if (zend_string_equals_literal(key, "maxResponseNodes")) valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) > 0 && Z_LVAL_P(value) <= 1048576;
        else if (zend_string_equals_literal(key, "adapter") || zend_string_equals_literal(key, "tokenProvider")) valid = zend_is_callable(value, 0, NULL);
        else if (zend_string_equals_literal(key, "username") || zend_string_equals_literal(key, "password") || zend_string_equals_literal(key, "token") ||
            zend_string_equals_literal(key, "scope") || zend_string_equals_literal(key, "apiVersion") || zend_string_equals_literal(key, "caFile") || zend_string_equals_literal(key, "peerName") || zend_string_equals_literal(key, "origin") ||
            zend_string_equals_literal(key, "metricNames") || zend_string_equals_literal(key, "metricTimespan") || zend_string_equals_literal(key, "metricInterval") || zend_string_equals_literal(key, "metricAggregation") || zend_string_equals_literal(key, "metricFilter")) valid = Z_TYPE_P(value) == IS_STRING && Z_STRLEN_P(value) <= 65536 && art_m_clean(Z_STR_P(value));
        if (!valid) goto invalid;
        if (zend_string_equals_literal(key, "apiVersion")) {
            size_t i;
            if (!Z_STRLEN_P(value) || Z_STRLEN_P(value) > 64) goto invalid;
            for (i = 0; i < Z_STRLEN_P(value); i++) {
                unsigned ch = (unsigned char) Z_STRVAL_P(value)[i];
                if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '-' || ch == '.')) goto invalid;
            }
        }
        ZVAL_COPY(&copy, value); zend_hash_update(Z_ARRVAL(values), key, &copy);
    } ZEND_HASH_FOREACH_END();
    url = php_url_parse_ex(ZSTR_VAL(endpoint), ZSTR_LEN(endpoint));
    if (!url || !url->scheme || !url->host || url->user || url->pass || url->query || url->fragment ||
        (!zend_string_equals_literal(url->scheme, "https") && !(insecure && zend_string_equals_literal(url->scheme, "http")))) goto invalid;
    if (zend_hash_str_exists(Z_ARRVAL(values), "token", 5) && zend_hash_str_exists(Z_ARRVAL(values), "tokenProvider", 13)) goto invalid;
    add_assoc_str(&values, "provider", zend_string_copy(provider));
    {
        size_t length = ZSTR_LEN(endpoint); while (length && ZSTR_VAL(endpoint)[length - 1] == '/') length--;
        add_assoc_stringl(&values, "endpoint", ZSTR_VAL(endpoint), length);
    }
    if (url) php_url_free(url);
    ZVAL_COPY_VALUE(&ART_OBJ(ZEND_THIS)->refs[ART_REF_PAYLOAD], &values); return;
invalid:
    if (url) php_url_free(url);
    zval_ptr_dtor(&values);
    art_throw("Недопустимые параметры Management; HTTP требует allowInsecureHttp=true, credentials задаются отдельно");
}

static int art_m_code(zval *node)
{
    const char *text = art_management_text(node);
    if (!text || strlen(text) != 3 || text[0] < '1' || text[0] > '5' || text[1] < '0' || text[1] > '9' || text[2] < '0' || text[2] > '9') return 0;
    return (text[0] - '0') * 100 + (text[1] - '0') * 10 + text[2] - '0';
}
static void art_m_replace(zval *result, zval *data)
{
    zval copy; ZVAL_COPY(&copy, data); zend_hash_str_update(Z_ARRVAL_P(result), "data", 4, &copy);
}
static void art_m_preserve(zval *result)
{
    zval copy; ZVAL_COPY(&copy, art_m_data(result)); add_assoc_zval(result, "response", &copy);
}
static void art_m_jolokia(art_management_call *c, const char *type, const char *resource, const char *attribute, zval *result)
{
    smart_str body = {0};
    smart_str_appends(&body, "{\"type\":"); art_management_quote(&body, type, strlen(type));
    if (resource && *resource) {
        smart_str_appends(&body, strcmp(type, "list") == 0 ? ",\"path\":" : ",\"mbean\":"); art_management_quote(&body, resource, strlen(resource));
    }
    if (attribute) { smart_str_appends(&body, ",\"attribute\":"); art_management_quote(&body, attribute, strlen(attribute)); }
    smart_str_appends(&body, ",\"config\":{\"maxDepth\":0,\"maxCollectionSize\":0,\"maxObjects\":0,\"includeStackTrace\":false,\"includeRequest\":false}}"); smart_str_0(&body);
    art_m_http(c, c->endpoint, body.s, result); smart_str_free(&body);
    if (art_m_ok(result)) {
        zval *root = art_m_data(result), *value = art_management_member(root, "value");
        int code = art_m_code(art_management_member(root, "status"));
        if (code != 200 || !value) {
            const char *kind = art_management_text(art_management_member(root, "error_type"));
            const char *error = art_management_text(art_management_member(root, "error"));
            const char *status = code ? art_m_status(code) : "invalid_response";
            if (kind && (strstr(kind, "InstanceNotFoundException") || strstr(kind, "AttributeNotFoundException"))) status = "missing";
            else if (kind && strstr(kind, "SecurityException")) status = "forbidden";
            else if (code == 400 && error && strstr(error, "No MBean '")) status = "missing";
            zval_ptr_dtor(result); art_m_result(c, result, status, code, NULL);
        } else { art_m_preserve(result); art_m_replace(result, value); }
    }
}

static zend_string *art_m_jmx_path(const char *resource)
{
    const char *colon = strchr(resource, ':'); smart_str path = {0}; const char *p;
    if (!colon || colon == resource || !colon[1]) return NULL;
    for (p = resource; *p; p++) {
        if (p == colon) smart_str_appendc(&path, '/');
        else { if (*p == '!' || *p == '/') smart_str_appendc(&path, '!'); smart_str_appendc(&path, *p); }
    }
    smart_str_appends(&path, "/attr"); smart_str_0(&path); return path.s;
}
static bool art_m_jmx(art_management_call *c)
{
    return strcmp(c->provider, "artemis") == 0 || strcmp(c->provider, "activemq-classic") == 0 || strcmp(c->provider, "jolokia") == 0;
}
static zend_string *art_m_url(art_management_call *c, const char *path, const char *version)
{
    if (!art_m_path(path)) return NULL;
    return zend_strpprintf(0, "%s%s%s%s%s", c->endpoint, *path == '/' ? "" : "/", path, version ? "?api-version=" : "", version ? version : "");
}

static void art_m_query(art_management_call *c, const char *operation, const char *resource, zval *result)
{
    zend_string *url = NULL;
    bool catalog = strcmp(operation, "catalog") == 0, attributes = strcmp(operation, "attributes") == 0;
    if (art_m_jmx(c)) {
        if (attributes) {
            zend_string *path = art_m_jmx_path(resource);
            if (!path) { art_m_result(c, result, "missing", 0, NULL); return; }
            art_m_jolokia(c, "list", ZSTR_VAL(path), NULL, result); zend_string_release(path);
        } else art_m_jolokia(c, catalog ? "list" : strcmp(operation, "resources") == 0 ? "search" : "read", catalog ? NULL : *resource ? resource : "*:*", NULL, result);
        return;
    }
    if (strcmp(c->provider, "qpid") == 0) {
        if (catalog || attributes) url = art_m_url(c, "/service/metadata", NULL);
        else {
            const char *version = art_m_string(c, "apiVersion", "latest");
            zend_string *path = zend_strpprintf(0, "/api/%s/%s", version, *resource == '/' ? resource + 1 : *resource ? resource : "broker");
            url = art_m_url(c, ZSTR_VAL(path), NULL); zend_string_release(path);
        }
    } else if (strcmp(c->provider, "azure") == 0) {
        const char *scope = art_m_string(c, "scope", ""), *version = art_m_string(c, "apiVersion", "2024-01-01");
        zend_string *path;
        if (!*scope || strncmp(scope, "/subscriptions/", 15) != 0 || !art_m_path(scope)) { art_m_result(c, result, "unsupported", 0, NULL); return; }
        if (catalog) {
            const char *end = strchr(scope + 15, '/');
            path = zend_strpprintf(0, "%.*s/providers/Microsoft.ServiceBus", (int) (end ? end - scope : (ptrdiff_t) strlen(scope)), scope);
        }
        else if (!*resource) path = zend_strpprintf(0, "%s/providers/Microsoft.ServiceBus/namespaces", scope);
        else {
            if (strncmp(resource, scope, strlen(scope)) != 0 || resource[strlen(scope)] != '/' || !strstr(resource, "/providers/Microsoft.ServiceBus/namespaces")) { art_m_result(c, result, "forbidden", 0, NULL); return; }
            path = zend_string_init(resource, strlen(resource), 0);
        }
        if (strcmp(operation, "metrics") == 0 || strcmp(operation, "metricDefinitions") == 0) {
            zend_string *extended = zend_strpprintf(0, "%s/providers/Microsoft.Insights/%s", ZSTR_VAL(path), strcmp(operation, "metrics") == 0 ? "metrics" : "metricDefinitions");
            zend_string_release(path); path = extended; version = strcmp(operation, "metrics") == 0 ? "2023-10-01" : "2018-01-01";
        }
        url = art_m_url(c, ZSTR_VAL(path), version); zend_string_release(path);
    } else { art_m_result(c, result, "unsupported", 0, NULL); return; }
    if (!url) { art_m_result(c, result, "missing", 0, NULL); return; }
    if (strcmp(c->provider, "azure") == 0 && strcmp(operation, "metrics") == 0) {
        const char *names[] = {"metricNames", "metricTimespan", "metricInterval", "metricAggregation", "metricFilter"};
        const char *query[] = {"metricnames", "timespan", "interval", "aggregation", "$filter"};
        size_t i;
        for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (art_m_option(c, names[i])) {
            const char *text = art_m_string(c, names[i], "");
            zend_string *encoded = php_raw_url_encode(text, strlen(text));
            zend_string *extended = zend_strpprintf(0, "%s&%s=%s", ZSTR_VAL(url), query[i], ZSTR_VAL(encoded));
            zend_string_release(encoded); zend_string_release(url); url = extended;
        }
    }
    art_m_http(c, ZSTR_VAL(url), NULL, result); zend_string_release(url);
    if (art_m_ok(result) && strcmp(c->provider, "qpid") == 0 && strcmp(operation, "read") == 0) {
        zval *data = art_m_data(result), *type = zend_hash_str_find(Z_ARRVAL_P(data), "type", 4), *items = art_management_value(data);
        if (type && zend_string_equals_literal(Z_STR_P(type), "array") && Z_TYPE_P(items) == IS_ARRAY) {
            if (zend_hash_num_elements(Z_ARRVAL_P(items)) == 1) { zval *first = zend_hash_index_find(Z_ARRVAL_P(items), 0); art_m_preserve(result); art_m_replace(result, first); }
            else if (zend_hash_num_elements(Z_ARRVAL_P(items)) == 0) { zval_ptr_dtor(result); art_m_result(c, result, "missing", 404, NULL); }
        }
    }
}

static bool art_m_custom(art_management_call *c, const char *operation, zval *arguments, zval *result)
{
    zval *adapter = art_m_option(c, "adapter"), parameters[2];
    if (!adapter) return false;
    ZVAL_STRING(&parameters[0], operation); ZVAL_COPY(&parameters[1], arguments);
    ZVAL_UNDEF(result);
    if (call_user_function(EG(function_table), NULL, adapter, result, 2, parameters) != SUCCESS ||
        Z_TYPE_P(result) != IS_ARRAY || !zend_hash_str_exists(Z_ARRVAL_P(result), "status", 6)) {
        if (!Z_ISUNDEF_P(result)) zval_ptr_dtor(result);
        art_m_result(c, result, "invalid_response", 0, NULL);
    }
    zval_ptr_dtor(&parameters[0]); zval_ptr_dtor(&parameters[1]); return true;
}
static bool art_m_arguments(zend_string *resource)
{
    if (!art_m_clean(resource) || ZSTR_LEN(resource) > 16384) { art_throw("Недопустимый идентификатор ресурса управления"); return false; }
    return true;
}

static bool art_m_offset(const char *cursor, size_t *offset, const char **tail)
{
    const unsigned char *p = (const unsigned char *) cursor; *offset = 0;
    while (*p >= '0' && *p <= '9') {
        if (*offset > (SIZE_MAX - (*p - '0')) / 10) return false;
        *offset = *offset * 10 + (*p++ - '0');
    }
    *tail = (const char *) p;
    return p != (const unsigned char *) cursor || *p == 0;
}

/** Возвращает опубликованный каталог ресурсов/модели без вызовов управляющих операций. */
PHP_METHOD(Artemis_Management, getCatalog)
{
    art_management_call c; zval arguments;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_m_init_call(ZEND_THIS, &c)) return;
    array_init(&arguments);
    if (!art_m_custom(&c, "catalog", &arguments, return_value)) art_m_query(&c, "catalog", "", return_value);
    zval_ptr_dtor(&arguments);
}

/** Перечисляет страницу ресурсов; cursor является непрозрачным продолжением предыдущего ответа. */
PHP_METHOD(Artemis_Management, listResources)
{
    art_management_call c; zend_string *resource = NULL, *cursor = NULL; zend_long limit = 100;
    size_t offset = 0; const char *tail = "", *path; zend_string *current = NULL;
    zval arguments, *data, *items, page, entries, *entry;
    ZEND_PARSE_PARAMETERS_START(0, 3)
        Z_PARAM_OPTIONAL Z_PARAM_STR(resource) Z_PARAM_STR(cursor) Z_PARAM_LONG(limit)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_m_init_call(ZEND_THIS, &c) || (resource && !art_m_arguments(resource))) return;
    if (limit < 1 || limit > 1000 || (cursor && (!art_m_clean(cursor) || ZSTR_LEN(cursor) > 16384))) { art_throw("Недопустимая страница Management"); return; }
    path = resource ? ZSTR_VAL(resource) : "";
    c.resource = path;
    array_init(&arguments); add_assoc_string(&arguments, "resource", path); add_assoc_string(&arguments, "cursor", cursor ? ZSTR_VAL(cursor) : ""); add_assoc_long(&arguments, "limit", limit);
    if (art_m_custom(&c, "resources", &arguments, return_value)) { zval_ptr_dtor(&arguments); return; }
    zval_ptr_dtor(&arguments);
    if (cursor && !art_m_offset(ZSTR_VAL(cursor), &offset, &tail)) { art_throw("Недопустимая страница Management"); return; }
    if (*tail) {
        if (strcmp(c.provider, "azure") != 0 || *tail != '|' || strncmp(tail + 1, c.endpoint, strlen(c.endpoint)) != 0 || tail[1 + strlen(c.endpoint)] != '/') { art_m_result(&c, return_value, "forbidden", 0, NULL); return; }
        current = zend_string_init(tail + 1, strlen(tail + 1), 0);
        {
            php_url *url = php_url_parse(ZSTR_VAL(current)); const char *scope = art_m_string(&c, "scope", "");
            bool safe = url && !url->user && !url->pass && !url->fragment && url->path && *scope &&
                strncmp(ZSTR_VAL(url->path), scope, strlen(scope)) == 0 && ZSTR_VAL(url->path)[strlen(scope)] == '/' && art_m_path(ZSTR_VAL(url->path));
            if (url) php_url_free(url);
            if (!safe) { zend_string_release(current); art_m_result(&c, return_value, "forbidden", 0, NULL); return; }
        }
        art_m_http(&c, ZSTR_VAL(current), NULL, return_value);
    } else art_m_query(&c, "resources", path, return_value);
    if (!art_m_ok(return_value)) { if (current) zend_string_release(current); return; }
    data = art_m_data(return_value);
    if (strcmp(c.provider, "azure") == 0) data = art_management_member(data, "value");
    items = art_management_value(data);
    {
        zval *type = data && Z_TYPE_P(data) == IS_ARRAY ? zend_hash_str_find(Z_ARRVAL_P(data), "type", 4) : NULL;
        if (!type || !zend_string_equals_literal(Z_STR_P(type), "array") || !items || Z_TYPE_P(items) != IS_ARRAY) {
            if (current) zend_string_release(current);
            zval_ptr_dtor(return_value); art_m_result(&c, return_value, "invalid_response", 0, NULL); return;
        }
    }
    art_m_preserve(return_value); array_init(&page); add_assoc_string(&page, "type", "array"); array_init(&entries);
    {
        size_t i = 0, taken = 0;
        ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(items), entry) {
            if (i++ >= offset && taken < (size_t) limit) { zval copy; ZVAL_COPY(&copy, entry); add_next_index_zval(&entries, &copy); taken++; }
        } ZEND_HASH_FOREACH_END();
        if (offset > i) { zval_ptr_dtor(&page); zval_ptr_dtor(&entries); if (current) zend_string_release(current); zval_ptr_dtor(return_value); art_m_result(&c, return_value, "missing", 0, NULL); return; }
        if (offset + taken < i) {
            zend_string *next = strcmp(c.provider, "azure") == 0 && current ? zend_strpprintf(0, "%llu|%s", (unsigned long long) (offset + taken), ZSTR_VAL(current)) : zend_strpprintf(0, "%llu", (unsigned long long) (offset + taken));
            add_assoc_str(return_value, "nextCursor", next);
        } else if (strcmp(c.provider, "azure") == 0) {
            zval *raw = zend_hash_str_find(Z_ARRVAL_P(return_value), "response", 8);
            const char *next = art_management_text(art_management_member(raw, "nextLink"));
            if (next && *next) add_assoc_str(return_value, "nextCursor", zend_strpprintf(0, "0|%s", next));
        }
    }
    add_assoc_zval(&page, "value", &entries); art_m_replace(return_value, &page); zval_ptr_dtor(&page);
    if (current) zend_string_release(current);
}

/* ARM не публикует runtime-схему атрибутов: каталог различает наблюдаемый JSON-тип и объявленный тип. */
static bool art_m_fields(zval *node, zend_string *path, zval *catalog, size_t *budget)
{
    zval *type = zend_hash_str_find(Z_ARRVAL_P(node), "type", 4), *value = art_management_value(node), *item;
    bool object = zend_string_equals_literal(Z_STR_P(type), "object"), list = zend_string_equals_literal(Z_STR_P(type), "array");
    size_t index = 0;
    if (!object && !list) return true;
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(value), item) {
        zval *key = object ? zend_hash_index_find(Z_ARRVAL_P(item), 0) : NULL;
        zval *child = object ? zend_hash_index_find(Z_ARRVAL_P(item), 1) : item;
        zval *kind = zend_hash_str_find(Z_ARRVAL_P(child), "type", 4), row;
        smart_str pointer = {0}; size_t i;
        if (!*budget) return false;
        (*budget)--;
        if (path) smart_str_append(&pointer, path);
        smart_str_appendc(&pointer, '/');
        if (key) {
            for (i = 0; i < Z_STRLEN_P(key); i++) {
                char ch = Z_STRVAL_P(key)[i];
                if (ch == '~') smart_str_appends(&pointer, "~0"); else if (ch == '/') smart_str_appends(&pointer, "~1"); else smart_str_appendc(&pointer, ch);
            }
        } else { zend_string *number = zend_strpprintf(0, "%llu", (unsigned long long) index++); smart_str_append(&pointer, number); zend_string_release(number); }
        smart_str_0(&pointer); array_init(&row);
        add_assoc_string(&row, "status", "ok"); add_assoc_str(&row, "jsonType", zend_string_copy(Z_STR_P(kind)));
        add_assoc_null(&row, "declaredType"); add_assoc_string(&row, "origin", "response");
        zend_hash_update(Z_ARRVAL_P(catalog), pointer.s, &row);
        if (!art_m_fields(child, pointer.s, catalog, budget)) { smart_str_free(&pointer); return false; }
        smart_str_free(&pointer);
    } ZEND_HASH_FOREACH_END();
    return true;
}

/** Возвращает нативные типы и описания атрибутов, которые публикует интерфейс управления. */
PHP_METHOD(Artemis_Management, getAttributes)
{
    art_management_call c; zend_string *resource = NULL; zval arguments;
    ZEND_PARSE_PARAMETERS_START(1, 1) Z_PARAM_STR(resource) ZEND_PARSE_PARAMETERS_END();
    if (!art_m_init_call(ZEND_THIS, &c) || !art_m_arguments(resource)) return;
    c.resource = ZSTR_VAL(resource);
    array_init(&arguments); add_assoc_str(&arguments, "resource", zend_string_copy(resource));
    if (!art_m_custom(&c, "attributes", &arguments, return_value)) art_m_query(&c, "attributes", ZSTR_VAL(resource), return_value);
    zval_ptr_dtor(&arguments);
    if (art_m_ok(return_value) && strcmp(c.provider, "qpid") == 0 && !art_m_option(&c, "adapter")) {
        const char *begin = ZSTR_VAL(resource); size_t length; zval *pair, *found = NULL, *pairs = art_management_value(art_m_data(return_value));
        if (*begin == '/') begin++;
        length = strcspn(begin, "/");
        if (pairs && Z_TYPE_P(pairs) == IS_ARRAY) ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(pairs), pair) {
            zval *key = zend_hash_index_find(Z_ARRVAL_P(pair), 0);
            if (zend_binary_strcasecmp(begin, length, Z_STRVAL_P(key), Z_STRLEN_P(key)) == 0) { found = zend_hash_index_find(Z_ARRVAL_P(pair), 1); break; }
        } ZEND_HASH_FOREACH_END();
        if (found) { art_m_preserve(return_value); art_m_replace(return_value, found); }
        else { zval_ptr_dtor(return_value); art_m_result(&c, return_value, "missing", 0, NULL); }
    } else if (art_m_ok(return_value) && strcmp(c.provider, "azure") == 0 && !art_m_option(&c, "adapter")) {
        zval catalog; size_t budget = 4096; bool complete;
        array_init(&catalog); complete = art_m_fields(art_m_data(return_value), NULL, &catalog, &budget);
        add_assoc_zval(return_value, "attributeCatalog", &catalog);
        if (!complete) { add_assoc_bool(return_value, "partial", true); add_assoc_string(return_value, "status", "limit_exceeded"); }
    }
}

static zval *art_m_pointer(zval *node, const char *pointer)
{
    const char *p = pointer;
    if (*p != '/') return art_management_member(node, p);
    while (*p == '/') {
        smart_str key = {0}; p++;
        while (*p && *p != '/') {
            char ch = *p++;
            if (ch == '~') { if (*p == '0') ch = '~'; else if (*p == '1') ch = '/'; else { smart_str_free(&key); return NULL; } p++; }
            smart_str_appendc(&key, ch);
        }
        smart_str_0(&key);
        {
            zval *type = node ? zend_hash_str_find(Z_ARRVAL_P(node), "type", 4) : NULL;
            if (type && zend_string_equals_literal(Z_STR_P(type), "array")) {
                size_t index; const char *tail;
                const char *text = key.s ? ZSTR_VAL(key.s) : "";
                zval *list = art_management_value(node);
                node = *text && !(text[0] == '0' && text[1]) && art_m_offset(text, &index, &tail) && !*tail ? zend_hash_index_find(Z_ARRVAL_P(list), (zend_ulong) index) : NULL;
            } else node = art_management_member(node, key.s ? ZSTR_VAL(key.s) : "");
        }
        smart_str_free(&key);
        if (!node) return NULL;
    }
    return node;
}

/** Читает все опубликованные значения либо выбранные атрибуты с отдельным статусом каждого. */
PHP_METHOD(Artemis_Management, read)
{
    art_management_call c; zend_string *resource = NULL; zval *attributes = NULL, *attribute;
    zval arguments, requested, values, statuses; bool partial = false;
    ZEND_PARSE_PARAMETERS_START(1, 2) Z_PARAM_STR(resource) Z_PARAM_OPTIONAL Z_PARAM_ARRAY(attributes) ZEND_PARSE_PARAMETERS_END();
    if (!art_m_init_call(ZEND_THIS, &c) || !art_m_arguments(resource)) return;
    c.resource = ZSTR_VAL(resource);
    if (attributes && zend_hash_num_elements(Z_ARRVAL_P(attributes)) > 1024) { art_throw("Допускается до 1024 атрибутов за вызов"); return; }
    if (attributes) ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(attributes), attribute) {
        ZVAL_DEREF(attribute);
        if (Z_TYPE_P(attribute) != IS_STRING || !art_m_arguments(Z_STR_P(attribute))) { if (!EG(exception)) art_throw("Имена атрибутов должны быть строками"); return; }
    } ZEND_HASH_FOREACH_END();
    array_init(&arguments); add_assoc_str(&arguments, "resource", zend_string_copy(resource));
    if (attributes) { zval copy; ZVAL_COPY(&copy, attributes); add_assoc_zval(&arguments, "attributes", &copy); }
    if (art_m_custom(&c, "read", &arguments, return_value)) { zval_ptr_dtor(&arguments); return; }
    zval_ptr_dtor(&arguments);
    array_init(&requested);
    if (art_m_jmx(&c)) {
        zval catalog; zend_string *path = art_m_jmx_path(ZSTR_VAL(resource));
        if (!path) { zval_ptr_dtor(&requested); art_m_result(&c, return_value, "missing", 0, NULL); return; }
        art_m_jolokia(&c, "list", ZSTR_VAL(path), NULL, &catalog); zend_string_release(path);
        if (!art_m_ok(&catalog)) { zval_ptr_dtor(&requested); ZVAL_COPY_VALUE(return_value, &catalog); return; }
        if (attributes && zend_hash_num_elements(Z_ARRVAL_P(attributes))) {
            ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(attributes), attribute) { zval copy; ZVAL_DEREF(attribute); ZVAL_COPY(&copy, attribute); add_next_index_zval(&requested, &copy); } ZEND_HASH_FOREACH_END();
        } else {
            zval *pairs = art_management_value(art_m_data(&catalog)), *pair;
            if (pairs && Z_TYPE_P(pairs) == IS_ARRAY && zend_hash_num_elements(Z_ARRVAL_P(pairs)) > 1024) {
                zval_ptr_dtor(&catalog); zval_ptr_dtor(&requested); art_m_result(&c, return_value, "limit_exceeded", 0, NULL); return;
            }
            if (pairs && Z_TYPE_P(pairs) == IS_ARRAY) ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(pairs), pair) {
                zval *key = zend_hash_index_find(Z_ARRVAL_P(pair), 0), copy;
                if (zend_hash_num_elements(Z_ARRVAL(requested)) >= 1024) break;
                ZVAL_COPY(&copy, key); add_next_index_zval(&requested, &copy);
            } ZEND_HASH_FOREACH_END();
        }
        art_m_result(&c, return_value, "ok", 200, NULL); array_init(&values); array_init(&statuses);
        ZEND_HASH_FOREACH_VAL(Z_ARRVAL(requested), attribute) {
            zval one, row, *status, *declared;
            art_m_jolokia(&c, "read", ZSTR_VAL(resource), Z_STRVAL_P(attribute), &one);
            status = zend_hash_str_find(Z_ARRVAL(one), "status", 6);
            array_init(&row); add_assoc_str(&row, "status", zend_string_copy(Z_STR_P(status)));
            declared = art_management_member(art_m_data(&catalog), Z_STRVAL_P(attribute));
            if (declared) { zval copy; ZVAL_COPY(&copy, declared); add_assoc_zval(&row, "metadata", &copy); }
            if (art_m_ok(&one)) {
                zval pair, data; array_init(&pair); add_next_index_str(&pair, zend_string_copy(Z_STR_P(attribute)));
                ZVAL_COPY(&data, art_m_data(&one)); add_next_index_zval(&pair, &data); add_next_index_zval(&values, &pair);
                ZVAL_COPY(&data, art_m_data(&one)); add_assoc_zval(&row, "value", &data);
            } else { partial = true; add_assoc_null(&row, "value"); }
            zend_hash_update(Z_ARRVAL(statuses), Z_STR_P(attribute), &row); zval_ptr_dtor(&one);
        } ZEND_HASH_FOREACH_END();
        {
            zval data; array_init(&data); add_assoc_string(&data, "type", "object"); add_assoc_zval(&data, "value", &values); art_m_replace(return_value, &data); zval_ptr_dtor(&data);
        }
        zval_ptr_dtor(&catalog);
    } else {
        art_m_query(&c, "read", ZSTR_VAL(resource), return_value);
        if (!art_m_ok(return_value)) { zval_ptr_dtor(&requested); return; }
        array_init(&statuses);
        if (attributes) ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(attributes), attribute) {
            zval row, *found; ZVAL_DEREF(attribute);
            found = art_m_pointer(art_m_data(return_value), Z_STRVAL_P(attribute));
            array_init(&row); add_assoc_string(&row, "status", found ? "ok" : "missing");
            if (found) { zval copy; ZVAL_COPY(&copy, found); add_assoc_zval(&row, "value", &copy); }
            else { add_assoc_null(&row, "value"); partial = true; }
            zend_hash_update(Z_ARRVAL(statuses), Z_STR_P(attribute), &row);
        } ZEND_HASH_FOREACH_END();
    }
    add_assoc_zval(return_value, "attributes", &statuses); add_assoc_bool(return_value, "partial", partial);
    if (partial) add_assoc_string(return_value, "status", "partial");
    zval_ptr_dtor(&requested);
}

static void art_m_metrics(INTERNAL_FUNCTION_PARAMETERS, const char *operation)
{
    art_management_call c; zend_string *resource = NULL; zval arguments;
    ZEND_PARSE_PARAMETERS_START(1, 1) Z_PARAM_STR(resource) ZEND_PARSE_PARAMETERS_END();
    if (!art_m_init_call(ZEND_THIS, &c) || !art_m_arguments(resource)) return;
    c.resource = ZSTR_VAL(resource);
    array_init(&arguments); add_assoc_str(&arguments, "resource", zend_string_copy(resource));
    if (!art_m_custom(&c, operation, &arguments, return_value)) {
        if (strcmp(c.provider, "azure") == 0) art_m_query(&c, operation, ZSTR_VAL(resource), return_value);
        else art_m_result(&c, return_value, "unsupported", 0, NULL);
    }
    zval_ptr_dtor(&arguments);
}
/** Возвращает доступные Azure Monitor metricDefinitions с опубликованными единицами и измерениями. */
PHP_METHOD(Artemis_Management, getMetricDefinitions) { art_m_metrics(INTERNAL_FUNCTION_PARAM_PASSTHRU, "metricDefinitions"); }
/** Возвращает опубликованные метрики Azure Monitor; права чтения проверяет отдельный интерфейс. */
PHP_METHOD(Artemis_Management, readMetrics) { art_m_metrics(INTERNAL_FUNCTION_PARAM_PASSTHRU, "metrics"); }
