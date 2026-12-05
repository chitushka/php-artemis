#include "artemis_core.h"

typedef struct {
    zend_string *host, *username, *password;
    zend_long port;
} art_server;

/* Полная проверка списка до первого подключения исключает частичное применение настроек. */
static bool art_servers(zval *input, art_server *servers, size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        zval *row = zend_hash_index_find(Z_ARRVAL_P(input), (zend_ulong) i), *value;
        zend_string *key;
        char address[PN_MAX_ADDR], port[16];
        int length;
        if (!row) { art_throw("endpoints должен быть списком серверов"); return false; }
        ZVAL_DEREF(row);
        if (Z_TYPE_P(row) != IS_ARRAY) { art_throw("Сервер должен быть массивом host/port/username/password"); return false; }
        servers[i].port = 5672;
        ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(row), key, value) {
            zend_string **field;
            ZVAL_DEREF(value);
            if (!key) { art_throw("Поля сервера должны иметь строковые имена"); return false; }
            if (zend_string_equals_literal(key, "port")) {
                if (Z_TYPE_P(value) != IS_LONG || Z_LVAL_P(value) < 1 || Z_LVAL_P(value) > 65535) {
                    art_throw("Порт сервера должен быть целым числом от 1 до 65535"); return false;
                }
                servers[i].port = Z_LVAL_P(value);
                continue;
            }
            if (zend_string_equals_literal(key, "host")) field = &servers[i].host;
            else if (zend_string_equals_literal(key, "username")) field = &servers[i].username;
            else if (zend_string_equals_literal(key, "password")) field = &servers[i].password;
            else { art_throw("Неизвестное поле сервера"); return false; }
            if (Z_TYPE_P(value) != IS_STRING) { art_throw("host/username/password должны быть строками"); return false; }
            if (!art_string(Z_STR_P(value), field != &servers[i].host)) return false;
            *field = zend_string_copy(Z_STR_P(value));
        } ZEND_HASH_FOREACH_END();
        if (!servers[i].host) { art_throw("Сервер требует host"); return false; }
        if (servers[i].password && ZSTR_LEN(servers[i].password) &&
            (!servers[i].username || !ZSTR_LEN(servers[i].username))) {
            art_throw("Непустой password требует username"); return false;
        }
        (void) snprintf(port, sizeof(port), "%ld", (long) servers[i].port);
        length = pn_proactor_addr(address, sizeof(address), ZSTR_VAL(servers[i].host), port);
        if (length < 0 || (size_t) length >= sizeof(address)) { art_throw("Слишком длинный адрес сервера"); return false; }
    }
    return true;
}

/* Перебор ограничен числом попыток и единым бюджетом; удвоение задержки не переполняет int. */
static bool art_retry_options(zval *input, size_t count, zend_long *attempts,
    zend_long *delay, zend_long *cap, zend_long *budget)
{
    zend_string *key;
    zval *value;
    *attempts = (zend_long) count; *delay = 100; *cap = 1000; *budget = 30000;
    if (!input) return true;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(input), key, value) {
        zend_long *field, minimum = 0, maximum = 60000;
        ZVAL_DEREF(value);
        if (!key) { art_throw("Настройки retry должны иметь строковые имена"); return false; }
        if (zend_string_equals_literal(key, "maxAttempts")) { field = attempts; minimum = 1; maximum = 64; }
        else if (zend_string_equals_literal(key, "initialBackoffMs")) field = delay;
        else if (zend_string_equals_literal(key, "maxBackoffMs")) field = cap;
        else if (zend_string_equals_literal(key, "totalTimeoutMs")) { field = budget; minimum = 1; maximum = INT_MAX; }
        else { art_throw("Неизвестная настройка retry"); return false; }
        if (Z_TYPE_P(value) != IS_LONG || Z_LVAL_P(value) < minimum || Z_LVAL_P(value) > maximum) {
            art_throw("Недопустимое значение настройки retry"); return false;
        }
        *field = Z_LVAL_P(value);
    } ZEND_HASH_FOREACH_END();
    if (*delay > *cap) { art_throw("initialBackoffMs не должен превышать maxBackoffMs"); return false; }
    return true;
}

/* Отказы аутентификации, TLS и протокола не маскируются переходом на другой сервер. */
static bool art_retryable(void)
{
    zval exception, phase_rv, condition_rv, *phase, *condition;
    zend_class_entry *ce;
    if (!EG(exception)) return false;
    ce = EG(exception)->ce;
    if (ce != art_connection_error_ce && ce != art_timeout_ce) return false;
    ZVAL_OBJ(&exception, EG(exception));
    phase = art_read(art_exception_ce, &exception, "phase", &phase_rv);
    if (Z_TYPE_P(phase) != IS_STRING || !zend_string_equals_literal(Z_STR_P(phase), "open")) return false;
    if (ce == art_timeout_ce) return true;
    condition = art_read(art_exception_ce, &exception, "conditionName", &condition_rv);
    return Z_TYPE_P(condition) == IS_NULL || (Z_TYPE_P(condition) == IS_STRING &&
        (zend_string_equals_literal(Z_STR_P(condition), "proton:io") ||
         zend_string_equals_literal(Z_STR_P(condition), "amqp:connection:forced") ||
         zend_string_equals_literal(Z_STR_P(condition), "amqp:resource-limit-exceeded")));
}

/* Отдельный таймер Proton не затрагивает таймеры и heartbeat пользовательских соединений. */
static bool art_backoff(zend_long delay)
{
    pn_proactor_t *timer;
    bool expired = false;
    if (delay == 0) return true;
    timer = pn_proactor();
    if (!timer) { art_throw("Не удалось выделить таймер failover"); return false; }
    pn_proactor_set_timeout(timer, (pn_millis_t) delay);
    while (!expired) {
        pn_event_batch_t *batch = pn_proactor_wait(timer);
        pn_event_t *event;
        while ((event = pn_event_batch_next(batch)) != NULL) {
            if (pn_event_type(event) == PN_PROACTOR_TIMEOUT) expired = true;
        }
        pn_proactor_done(timer, batch);
    }
    pn_proactor_free(timer);
    return true;
}

/* Диагностика содержит номера, но не копирует адреса и учётные данные в исключение. */
static void art_attempt_info(zend_long attempts, zend_long index)
{
    zval exception, value;
    if (!EG(exception) || !instanceof_function(EG(exception)->ce, art_exception_ce)) return;
    ZVAL_OBJ(&exception, EG(exception));
    ZVAL_LONG(&value, attempts); art_write(art_exception_ce, &exception, "attempts", &value);
    ZVAL_LONG(&value, index); art_write(art_exception_ce, &exception, "endpointIndex", &value);
}

/** Открывает новое соединение по списку серверов; повторяет только подключение, никогда доставку. */
PHP_METHOD(Artemis_Connection, connect)
{
    zval *endpoints = NULL, *options = NULL, *retry = NULL, candidate;
    art_server *servers;
    zend_long timeout = 5000, attempts, delay, cap, budget, attempt = 0, index = -1;
    uint64_t started;
    size_t count, i;
    ZEND_PARSE_PARAMETERS_START(1, 4)
        Z_PARAM_ARRAY(endpoints)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(timeout)
        Z_PARAM_OBJECT_OF_CLASS_EX(options, art_options_ce, 1, 0)
        Z_PARAM_ARRAY(retry)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_timeout(timeout)) return;
    count = zend_hash_num_elements(Z_ARRVAL_P(endpoints));
    if (count == 0 || count > 32) { art_throw("endpoints должен содержать от 1 до 32 серверов"); return; }
    if (!art_retry_options(retry, count, &attempts, &delay, &cap, &budget)) return;
    servers = ecalloc(count, sizeof(*servers));
    if (!art_servers(endpoints, servers, count)) goto cleanup;
    started = (uint64_t) pn_proactor_now_64();
    while (attempt < attempts) {
        uint64_t elapsed = (uint64_t) pn_proactor_now_64() - started;
        zend_long remaining;
        art_object *c;
        if (elapsed >= (uint64_t) budget) {
            art_raise(art_timeout_ce, "Исчерпан общий таймаут failover", "connect", NULL, 0, false);
            break;
        }
        remaining = budget - (zend_long) elapsed;
        index = attempt % (zend_long) count;
        object_init_ex(&candidate, art_connection_ce);
        c = ART_OBJ(&candidate);
        art_connection_init(c, timeout < remaining ? timeout : remaining, options);
        if (!EG(exception)) {
            /* Политика безопасности проверяется для всех серверов до первой сетевой попытки. */
            for (i = 0; i < count; i++) {
                if (servers[i].username && ZSTR_LEN(servers[i].username) &&
                    !art_option_bool(c, "tls") && !art_option_bool(c, "allowInsecureAuth")) {
                    art_raise(art_connection_error_ce, "SASL PLAIN без TLS требует allowInsecureAuth=true", "authentication", NULL, 0, false);
                    break;
                }
            }
        }
        if (!EG(exception)) {
            attempt++;
            art_connection_open(c, servers[index].host, servers[index].port, servers[index].username, servers[index].password);
        }
        if (!EG(exception)) {
            c->as.connection->timeout = timeout;
            ZVAL_COPY_VALUE(return_value, &candidate);
            goto cleanup;
        }
        zval_ptr_dtor(&candidate);
        if (attempt >= attempts || !art_retryable()) break;
        elapsed = (uint64_t) pn_proactor_now_64() - started;
        if (elapsed >= (uint64_t) budget || (uint64_t) delay >= (uint64_t) budget - elapsed) {
            zend_clear_exception();
            art_raise(art_timeout_ce, "Недостаточно общего таймаута для следующей попытки failover", "connect", NULL, 0, false);
            break;
        }
        zend_clear_exception();
        if (!art_backoff(delay)) break;
        delay = delay > cap / 2 ? cap : delay * 2;
    }
    art_attempt_info(attempt, index);
cleanup:
    for (i = 0; i < count; i++) {
        if (servers[i].host) zend_string_release(servers[i].host);
        if (servers[i].username) zend_string_release(servers[i].username);
        if (servers[i].password) zend_string_release(servers[i].password);
    }
    efree(servers);
}

/** Создаёт независимую сессию на новом соединении без переноса незавершённых доставок. */
PHP_METHOD(Artemis_Session, recreate)
{
    zval *connection = NULL;
    art_object *old;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(connection, art_connection_ce)
    ZEND_PARSE_PARAMETERS_END();
    old = art_connection_of(ART_OBJ(ZEND_THIS));
    if (!old) return;
    if (old == ART_OBJ(connection)) { art_throw("Восстановление требует нового Connection"); return; }
    art_session_create(connection, return_value);
}

/* Старый канал может быть уже закрыт: читаются только сохранённый адрес и PHP-ссылки. */
static void art_recreate_link(INTERNAL_FUNCTION_PARAMETERS, bool sender)
{
    zval *session = NULL;
    art_object *o = ART_OBJ(ZEND_THIS), *old, *next;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(session, art_session_ce)
    ZEND_PARSE_PARAMETERS_END();
    old = art_connection_of(o);
    if (!old) return;
    next = art_connection_of(ART_OBJ(session));
    if (!next) return;
    if (old == next) { art_throw("Восстановление канала требует нового Connection"); return; }
    if (!o->as.endpoint->address) { art_throw("Канал не имеет сохранённого адреса"); return; }
    art_link_create(session, o->as.endpoint->address, sender,
        Z_ISUNDEF(o->refs[ART_REF_PAYLOAD]) ? NULL : &o->refs[ART_REF_PAYLOAD], return_value);
}

/** Восстанавливает адрес отправителя в новой сессии; сообщения не переотправляются. */
PHP_METHOD(Artemis_Sender, recreate) { art_recreate_link(INTERNAL_FUNCTION_PARAM_PASSTHRU, true); }
/** Восстанавливает адрес получателя в новой сессии; старые Delivery не переносятся. */
PHP_METHOD(Artemis_Receiver, recreate) { art_recreate_link(INTERNAL_FUNCTION_PARAM_PASSTHRU, false); }
