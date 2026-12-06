#include "artemis_core.h"


/** Создаёт настройки соединения; timeoutMs задаёт предел ожидания в миллисекундах. */
PHP_METHOD(Artemis_Connection, __construct)
{
    zend_long timeout = 5000;
    zval *options = NULL;
    ZEND_PARSE_PARAMETERS_START(0, 2)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(timeout)
        Z_PARAM_OBJECT_OF_CLASS_EX(options, art_options_ce, 1, 0)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    art_connection_init(ART_OBJ(ZEND_THIS), timeout, options);
}

/* Общая настройка обычного соединения и каждой независимой попытки failover. */
void art_connection_init(art_object *o, zend_long timeout, zval *options)
{
    zval *values, rv;
    if (!art_timeout(timeout)) {
        return;
    }
    if (o->as.connection->used) {
        art_throw("Нельзя менять настройки использованного соединения");
        return;
    }
    o->as.connection->timeout = timeout;
    if (options) {
#if PHP_VERSION_ID < 80000
        values = zend_read_property(art_options_ce, options, "values", sizeof("values") - 1, 1, &rv);
#else
        values = zend_read_property(art_options_ce, Z_OBJ_P(options), "values", sizeof("values") - 1, 1, &rv);
#endif
        if (Z_TYPE_P(values) != IS_ARRAY) { art_throw("ConnectionOptions не инициализирован"); return; }
        if (!Z_ISUNDEF(o->refs[ART_REF_PAYLOAD])) { zval_ptr_dtor(&o->refs[ART_REF_PAYLOAD]); ZVAL_UNDEF(&o->refs[ART_REF_PAYLOAD]); }
        if (!art_options_copy(values, &o->refs[ART_REF_PAYLOAD])) return;
    }
    o->as.connection->max_message = (size_t) art_option_long(o, "maxMessageBytes", (zend_long) ART_MAX_MESSAGE);
    o->as.connection->max_properties = (size_t) art_option_long(o, "maxProperties", 1024);
    o->as.connection->max_buffered = (size_t) art_option_long(o, "maxBufferedBytes", 33554432);
    o->as.connection->max_unsettled = (size_t) art_option_long(o, "maxUnsettled", 128);
    o->as.connection->prefetch = (int) art_option_long(o, "prefetch", 1);
}

/** Открывает host:port, используя username/password для SASL PLAIN; возвращает void. */
PHP_METHOD(Artemis_Connection, open)
{
    zend_string *host = NULL, *username = NULL, *password = NULL;
    zend_long port = 5672;
    ZEND_PARSE_PARAMETERS_START(1, 4)
        Z_PARAM_STR(host)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(port)
        Z_PARAM_STR(username)
        Z_PARAM_STR(password)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    art_connection_open(ART_OBJ(ZEND_THIS), host, port, username, password);
}

/* Одна попытка никогда не восстанавливает использованный транспорт и не повторяет отправки. */
void art_connection_open(art_object *c, zend_string *host, zend_long port, zend_string *username, zend_string *password)
{
    char address[PN_MAX_ADDR], port_string[16], container[80];
    pn_transport_t *transport;
    pn_sasl_t *sasl;
    art_wait wait = {0};
    int length, result;
    bool websocket = art_option_string(c, "webSocketPath") != NULL;
    const char *mechanism = art_option_string(c, "saslMechanism");
    const char *hostname = art_option_string(c, "amqpHostname");
    uint64_t started = (uint64_t) pn_proactor_now_64();
    zend_long timeout;
    if (!art_string(host, false) || (username && !art_string(username, true)) ||
        (password && !art_string(password, true))) {
        return;
    }
    if (port < 1 || port > 65535) {
        art_throw("Порт должен быть от 1 до 65535");
        return;
    }
    if (c->as.connection->used) {
        art_throw("Соединение одноразовое: создайте новый объект Connection");
        return;
    }
    if (!mechanism) mechanism = username && ZSTR_LEN(username) ? "PLAIN" : "ANONYMOUS";
    if (strcmp(mechanism, "PLAIN") == 0 && (!username || !ZSTR_LEN(username))) {
        art_throw("SASL PLAIN требует имя пользователя"); return;
    }
    if (strcmp(mechanism, "PLAIN") != 0 && ((username && ZSTR_LEN(username)) || (password && ZSTR_LEN(password)))) {
        art_throw("Имя пользователя и пароль допустимы только для SASL PLAIN"); return;
    }
    if (strcmp(mechanism, "PLAIN") == 0 && !art_option_bool(c, "tls") && !art_option_bool(c, "allowInsecureAuth")) {
        art_raise(art_connection_error_ce, "SASL PLAIN без TLS требует allowInsecureAuth=true", "authentication", NULL, 0, false);
        return;
    }
    (void) snprintf(port_string, sizeof(port_string), "%ld", (long) port);
    length = pn_proactor_addr(address, sizeof(address), ZSTR_VAL(host), port_string);
    if (length < 0 || (size_t) length >= sizeof(address)) {
        art_throw("Слишком длинный адрес сервера");
        return;
    }
    c->as.connection->used = true;
    c->as.connection->proactor = websocket ? NULL : pn_proactor();
    c->as.connection->connection = pn_connection();
    transport = pn_transport();
    if ((!websocket && c->as.connection->proactor == NULL) || c->as.connection->connection == NULL || transport == NULL) {
        if (transport) pn_transport_free(transport);
        if (c->as.connection->connection) pn_connection_free(c->as.connection->connection);
        c->as.connection->connection = NULL;
        art_disconnect(c);
        art_throw("Не удалось выделить соединение Proton");
        return;
    }
    ART_G(container_sequence)++;
    (void) snprintf(container, sizeof(container), "php-artemis-%p-%llu-%llu", (void *) c,
        (unsigned long long) pn_proactor_now_64(), (unsigned long long) ART_G(container_sequence));
    pn_connection_set_container(c->as.connection->connection, container);
    pn_connection_set_hostname(c->as.connection->connection, art_option(c, "amqpHostname") ? hostname : ZSTR_VAL(host));
    if (!websocket && !art_tls(c, transport, ZSTR_VAL(host))) {
        pn_transport_free(transport);
        pn_connection_free(c->as.connection->connection);
        c->as.connection->connection = NULL;
        art_disconnect(c);
        return;
    }
    sasl = pn_sasl(transport);
    if (sasl == NULL) {
        pn_transport_free(transport);
        pn_connection_free(c->as.connection->connection);
        c->as.connection->connection = NULL;
        art_disconnect(c);
        art_throw("SASL недоступен в сборке Proton");
        return;
    }
    if (strcmp(mechanism, "PLAIN") == 0) {
        pn_connection_set_user(c->as.connection->connection, ZSTR_VAL(username));
        pn_connection_set_password(c->as.connection->connection, password ? ZSTR_VAL(password) : "");
        pn_sasl_set_allow_insecure_mechs(sasl, art_option_bool(c, "tls") || art_option_bool(c, "allowInsecureAuth"));
    }
    pn_sasl_allowed_mechs(sasl, mechanism);
    if (!art_remote_init(c, transport)) {
        pn_transport_free(transport); pn_connection_free(c->as.connection->connection);
        c->as.connection->connection = NULL; art_disconnect(c); return;
    }
    pn_transport_set_idle_timeout(transport, (pn_millis_t) art_option_long(c, "idleTimeoutMs", 30000));
    pn_connection_open(c->as.connection->connection);
    if (websocket) {
        if (!art_websocket_connect(c, ZSTR_VAL(host), port, transport)) { art_disconnect(c); return; }
    } else pn_proactor_connect2(c->as.connection->proactor, c->as.connection->connection, transport, address);
    wait.kind = ART_OPEN;
    wait.object = c;
    timeout = c->as.connection->timeout;
    if (websocket) {
        uint64_t elapsed = (uint64_t) pn_proactor_now_64() - started;
        timeout = elapsed >= (uint64_t) timeout ? 0 : timeout - (zend_long) elapsed;
    }
    result = timeout ? art_pump(c, &wait, timeout) : 0;
    if (result <= 0) {
        art_disconnect(c);
        if (result == 0) art_raise(art_timeout_ce, "Истёк таймаут подключения", "open", NULL, 0, false);
        return;
    }
    c->active = true;
}

/** Закрывает соединение и освобождает всю нативную иерархию; возвращает void. */
PHP_METHOD(Artemis_Connection, close)
{
    art_object *c = ART_OBJ(ZEND_THIS);
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (c->as.connection->operations) { art_disconnect(c); return; }
    if (c->as.connection->connection && c->active && !c->failed) {
        pn_connection_close(c->as.connection->connection);
        wait.kind = ART_CLOSE;
        wait.object = c;
        int result = art_pump(c, &wait, c->as.connection->timeout);
        if (result == 0) art_raise(art_timeout_ce, "Истёк таймаут закрытия", "close", NULL, 0, false);
        if (result > 0 && c->as.connection->websocket) art_websocket_finish(c);
    }
    art_disconnect(c);
}

/** Возвращает локальное состояние соединения без сетевого ожидания. */
PHP_METHOD(Artemis_Connection, isOpen)
{
    art_object *c = ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_NONE();
    RETURN_BOOL(c->active && c->as.connection->connection != NULL && !c->failed);
}

/** Создаёт нативную AMQP-сессию и возвращает объект Session. */
PHP_METHOD(Artemis_Connection, createSession)
{
    ZEND_PARSE_PARAMETERS_NONE();
    art_session_create(ZEND_THIS, return_value);
}

/* Родитель удерживается и при частично открытой сессии, чтобы её деструктор был безопасен. */
void art_session_create(zval *connection, zval *output)
{
    art_object *c, *s;
    art_wait wait = {0};
    if (!art_require(ART_OBJ(connection), &c)) return;
    object_init_ex(output, art_session_ce);
    s = ART_OBJ(output);
    ZVAL_COPY(&s->refs[ART_REF_PARENT], connection);
    s->as.endpoint->session = pn_session(c->as.connection->connection);
    if (!s->as.endpoint->session) {
        art_throw("Не удалось выделить сессию Proton");
        return;
    }
    art_remote_register(c, s, NULL);
    pn_session_open(s->as.endpoint->session);
    pn_session_set_context(s->as.endpoint->session, s);
    s->active = true;
    wait.kind = ART_SESSION;
    wait.object = s;
    if (art_pump(c, &wait, c->as.connection->timeout) == 0) {
        art_raise(art_timeout_ce, "Истёк таймаут открытия сессии", "open", NULL, 0, false);
    }
}

/** Запрещает создание endpoint без фабрики Connection/Session. */
PHP_METHOD(Artemis_Endpoint, __construct)
{
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    art_throw("Используйте фабричный метод Connection или Session");
}

/** Закрывает сессию либо канал; повторное закрытие допустимо, результат void. */
PHP_METHOD(Artemis_Endpoint, close)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (!o->active) return;
    c = art_connection_of(o);
    if (!c) return;
    art_remote_snapshot(o);
    if ((o->std.ce == art_sender_ce || o->std.ce == art_receiver_ce) && o->as.endpoint->operation) {
        art_disconnect(c); return;
    }
    if (c->as.connection->connection != NULL) {
        if (o->as.endpoint->link) pn_link_close(o->as.endpoint->link);
        else if (o->as.endpoint->session) pn_session_close(o->as.endpoint->session);
    }
    o->active = false;
    if (o->as.endpoint->buffer) { efree(o->as.endpoint->buffer); o->as.endpoint->buffer = NULL; o->as.endpoint->length = 0; o->as.endpoint->capacity = 0; }
}

void art_create_link(INTERNAL_FUNCTION_PARAMETERS, bool sender)
{
    zend_string *address = NULL;
    zval *options = NULL;
    ZEND_PARSE_PARAMETERS_START(1, 2)
        Z_PARAM_STR(address)
        Z_PARAM_OPTIONAL
        Z_PARAM_ARRAY(options)
    ZEND_PARSE_PARAMETERS_END();
    art_link_create(ZEND_THIS, address, sender, options, return_value);
}

/* Проверенный снимок не удерживает изменяемые PHP-ссылки на настройки терминусов. */
static bool art_link_options(zval *input, zval *output)
{
    zend_string *side, *key;
    zval *fields, *value;
    array_init(output);
    if (!input) return true;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(input), side, fields) {
        zval row;
        ZVAL_DEREF(fields);
        if (!side || (!zend_string_equals_literal(side, "source") && !zend_string_equals_literal(side, "target")) || Z_TYPE_P(fields) != IS_ARRAY) goto invalid;
        array_init(&row);
        zend_hash_update(Z_ARRVAL_P(output), side, &row);
        ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(fields), key, value) {
            bool valid = false;
            zval copy;
            ZVAL_DEREF(value);
            if (!key) goto invalid;
            if (zend_string_equals_literal(key, "address")) valid = Z_TYPE_P(value) == IS_STRING && Z_STRLEN_P(value) > 0 && Z_STRLEN_P(value) <= 65535 && !memchr(Z_STRVAL_P(value), '\0', Z_STRLEN_P(value));
            else if (zend_string_equals_literal(key, "durability")) valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) >= 0 && Z_LVAL_P(value) <= 2;
            else if (zend_string_equals_literal(key, "timeout")) valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) >= 0 && (uint64_t) Z_LVAL_P(value) <= UINT32_MAX;
            else if (zend_string_equals_literal(key, "dynamic")) valid = Z_TYPE_P(value) == IS_TRUE || Z_TYPE_P(value) == IS_FALSE;
            else if (zend_string_equals_literal(key, "expiryPolicy")) valid = Z_TYPE_P(value) == IS_STRING && (zend_string_equals_literal(Z_STR_P(value), "link-detach") || zend_string_equals_literal(Z_STR_P(value), "session-end") || zend_string_equals_literal(Z_STR_P(value), "connection-close") || zend_string_equals_literal(Z_STR_P(value), "never"));
            else if (zend_string_equals_literal(key, "distributionMode")) valid = zend_string_equals_literal(side, "source") && Z_TYPE_P(value) == IS_STRING && (zend_string_equals_literal(Z_STR_P(value), "copy") || zend_string_equals_literal(Z_STR_P(value), "move"));
            if (!valid) goto invalid;
            ZVAL_COPY(&copy, value);
            zend_hash_update(Z_ARRVAL(row), key, &copy);
        } ZEND_HASH_FOREACH_END();
    } ZEND_HASH_FOREACH_END();
    return true;
invalid:
    art_throw("Недопустимый параметр source/target канала"); return false;
}

static bool art_link_terminus(pn_terminus_t *terminus, zval *options, const char *side)
{
    zend_string *key;
    zval *value, *fields = zend_hash_str_find(Z_ARRVAL_P(options), side, strlen(side));
    if (!fields) return true;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(fields), key, value) {
        int result = 0;
        if (zend_string_equals_literal(key, "address")) result = pn_terminus_set_address(terminus, Z_STRVAL_P(value));
        else if (zend_string_equals_literal(key, "durability")) result = pn_terminus_set_durability(terminus, (pn_durability_t) Z_LVAL_P(value));
        else if (zend_string_equals_literal(key, "timeout")) result = pn_terminus_set_timeout(terminus, (pn_seconds_t) Z_LVAL_P(value));
        else if (zend_string_equals_literal(key, "dynamic")) result = pn_terminus_set_dynamic(terminus, Z_TYPE_P(value) == IS_TRUE);
        else if (zend_string_equals_literal(key, "distributionMode")) result = pn_terminus_set_distribution_mode(terminus, zend_string_equals_literal(Z_STR_P(value), "copy") ? PN_DIST_MODE_COPY : PN_DIST_MODE_MOVE);
        else if (zend_string_equals_literal(key, "expiryPolicy")) {
            pn_expiry_policy_t policy = zend_string_equals_literal(Z_STR_P(value), "link-detach") ? PN_EXPIRE_WITH_LINK : zend_string_equals_literal(Z_STR_P(value), "session-end") ? PN_EXPIRE_WITH_SESSION : zend_string_equals_literal(Z_STR_P(value), "connection-close") ? PN_EXPIRE_WITH_CONNECTION : PN_EXPIRE_NEVER;
            result = pn_terminus_set_expiry_policy(terminus, policy);
        }
        if (result != 0) { art_throw("Не удалось настроить терминус канала"); return false; }
    } ZEND_HASH_FOREACH_END();
    return true;
}

/* Адрес сохраняется независимо от Proton, в том числе после уничтожения старого транспорта. */
void art_link_create(zval *session, zend_string *address, bool sender, zval *options, zval *output)
{
    art_object *s = ART_OBJ(session), *c, *link;
    char name[80];
    art_wait wait = {0};
    if (!art_string(address, false) || !art_require(s, &c)) return;
    object_init_ex(output, sender ? art_sender_ce : art_receiver_ce);
    link = ART_OBJ(output);
    if (!art_link_options(options, &link->refs[ART_REF_PAYLOAD])) return;
    link->as.endpoint->address = zend_string_copy(address);
    ZVAL_COPY(&link->refs[ART_REF_PARENT], session);
    ZVAL_COPY(&link->refs[ART_REF_ROOT], &s->refs[ART_REF_PARENT]);
    c->as.connection->sequence++;
    (void) snprintf(name, sizeof(name), "php-%s-%llu", sender ? "sender" : "receiver",
        (unsigned long long) c->as.connection->sequence);
    link->as.endpoint->link = sender ? pn_sender(s->as.endpoint->session, name) : pn_receiver(s->as.endpoint->session, name);
    if (!link->as.endpoint->link) {
        art_throw("Не удалось выделить канал Proton");
        return;
    }
    if (pn_terminus_set_address(sender ? pn_link_target(link->as.endpoint->link) : pn_link_source(link->as.endpoint->link),
        ZSTR_VAL(address)) != 0) {
        art_throw("Не удалось задать адрес канала");
        return;
    }
    {
        const char *routing = art_option_string(c, "routingType");
        const char *capability = routing ? routing : "queue";
        if (strcmp(capability, "neutral") != 0 && pn_data_put_symbol(pn_terminus_capabilities(sender ? pn_link_target(link->as.endpoint->link) : pn_link_source(link->as.endpoint->link)),
            pn_bytes(strlen(capability), capability)) != 0) { art_throw("Не удалось задать тип маршрутизации"); return; }
    }
    if (!art_link_terminus(pn_link_source(link->as.endpoint->link), &link->refs[ART_REF_PAYLOAD], "source") ||
        !art_link_terminus(pn_link_target(link->as.endpoint->link), &link->refs[ART_REF_PAYLOAD], "target")) return;
    pn_link_set_snd_settle_mode(link->as.endpoint->link, PN_SND_UNSETTLED);
    pn_link_set_context(link->as.endpoint->link, link);
    pn_link_set_rcv_settle_mode(link->as.endpoint->link, PN_RCV_FIRST);
    art_remote_register(c, link, name);
    pn_link_open(link->as.endpoint->link);
    link->active = true;
    wait.kind = ART_LINK;
    wait.object = link;
    if (art_pump(c, &wait, c->as.connection->timeout) == 0) {
        art_raise(art_timeout_ce, "Истёк таймаут открытия канала", "open", NULL, 0, false);
    }
}

/** Создаёт отправителя на address и возвращает Sender. */
PHP_METHOD(Artemis_Session, createSender)
{
    art_create_link(INTERNAL_FUNCTION_PARAM_PASSTHRU, true);
}

/** Создаёт получателя на address и возвращает Receiver. */
PHP_METHOD(Artemis_Session, createReceiver)
{
    art_create_link(INTERNAL_FUNCTION_PARAM_PASSTHRU, false);
}

/** Передаёт Message и ждёт ACCEPTED от брокера; возвращает void. */
PHP_METHOD(Artemis_Sender, send)
{
    zval *message = NULL;
    zval capture;
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    size_t size = 0;
    int result;
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(message, art_message_ce)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_require(o, &c)) return;
    if (!art_message_encode(ART_OBJ(message), c->as.connection->max_message, &o->as.endpoint->buffer, &o->as.endpoint->capacity, &size)) return;
    art_delivery_prepare(ZEND_THIS, ART_OBJ(message), &capture); wait.capture=ART_OBJ(&capture);
    wait.kind = ART_SEND;
    wait.object = o;
    wait.bytes = o->as.endpoint->buffer;
    wait.size = size;
    result = art_pump(c, &wait, c->as.connection->timeout);
    if (o->as.endpoint->capacity > 65536) { efree(o->as.endpoint->buffer); o->as.endpoint->buffer = NULL; o->as.endpoint->capacity = 0; }
    if (result <= 0) {
        /* После неопределённого исхода отправки соединение нельзя использовать повторно. */
        bool unknown = wait.unknown || wait.delivery != NULL;
        art_delivery_failed(wait.capture, unknown);
        if (c->failed || unknown) art_disconnect(c);
        if (result == 0) art_raise(art_timeout_ce, unknown ? "Истёк таймаут отправки; результат доставки неизвестен" : "Истёк таймаут ожидания кредита", "send", NULL, 0, unknown);
    }
    zval_ptr_dtor(&capture);
}

/* Ручной режим удерживает delivery до явного settlement и не теряет связь с родителем. */
void art_receive(INTERNAL_FUNCTION_PARAMETERS, bool manual)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    zend_long timeout = 0;
    zend_bool timeout_is_null = 1;
    int result;
    art_wait wait = {0};
    if (zend_parse_parameters(ZEND_NUM_ARGS(), "|l!", &timeout, &timeout_is_null) == FAILURE) return;
    if (!art_require(o, &c)) return;
    if (timeout_is_null) timeout = c->as.connection->timeout;
    if (!art_timeout(timeout)) return;
    if (o->as.endpoint->unsettled >= c->as.connection->max_unsettled) { art_throw("Достигнут лимит неподтверждённых доставок"); return; }
    {
        size_t target = c->as.connection->max_unsettled - o->as.endpoint->unsettled;
        int current = pn_link_credit(o->as.endpoint->link) + pn_link_queued(o->as.endpoint->link);
        if (target > (size_t) c->as.connection->prefetch) target = (size_t) c->as.connection->prefetch;
        if (current >= 0 && (size_t) current < target) pn_link_flow(o->as.endpoint->link, (int) target - current);
    }
    wait.kind = ART_RECEIVE;
    wait.object = o;
    result = art_pump(c, &wait, timeout);
    if (result == 0) RETURN_NULL();
    if (result < 0) {
        if (c->failed) art_disconnect(c);
        return;
    }
    art_receive_result(ZEND_THIS, wait.delivery, manual, return_value);
}

void art_receive_result(zval *receiver, pn_delivery_t *native_delivery, bool manual, zval *return_value)
{
    art_object *o = ART_OBJ(receiver), *c = art_connection_of(o), *message;
    object_init_ex(return_value, art_message_ce);
    message = ART_OBJ(return_value);
    if (message->as.message == NULL) return;
    if (!art_message_import(message, o->as.endpoint->buffer ? o->as.endpoint->buffer : "", o->as.endpoint->length, true)) {
        pn_delivery_update(native_delivery, PN_REJECTED);
        pn_delivery_settle(native_delivery);
        o->as.endpoint->length = 0;
        art_raise(art_delivery_error_ce, "Получено некорректное или неподдерживаемое сообщение AMQP", "receive", NULL, PN_REJECTED, false);
        return;
    }
    {
        if (message->property_count > c->as.connection->max_properties) {
            pn_delivery_update(native_delivery, PN_REJECTED);
            pn_delivery_settle(native_delivery);
            o->as.endpoint->length = 0;
            art_raise(art_delivery_error_ce, "Превышен лимит свойств или неверный тип properties", "receive", NULL, PN_REJECTED, false);
            return;
        }
    }
    {
        zval value;
        art_object *delivery;
        ZVAL_COPY_VALUE(&value, return_value);
        object_init_ex(return_value, art_delivery_ce);
        delivery = ART_OBJ(return_value);
        ZVAL_COPY(&delivery->refs[ART_REF_PARENT], receiver);
        ZVAL_COPY(&delivery->refs[ART_REF_ROOT], &o->refs[ART_REF_ROOT]);
        ZVAL_COPY_VALUE(&delivery->refs[ART_REF_PAYLOAD], &value);
        delivery->as.delivery->delivery = native_delivery;
        art_delivery_record(delivery,native_delivery,"received",false,false,0);
        {
            zval *format=art_typed_member(&delivery->refs[ART_REF_REMOTE],"messageFormat"),*node=art_typed_member(format,"value"),*number=art_typed_member(node,"value");
            if(number && Z_TYPE_P(number)==IS_STRING && !zend_string_equals_literal(Z_STR_P(number),"0")){
                pn_delivery_update(native_delivery,PN_REJECTED);art_delivery_record(delivery,native_delivery,"settled",true,false,PN_REJECTED);pn_delivery_settle(native_delivery);
                delivery->as.delivery->delivery=NULL;delivery->as.delivery->settled=true;delivery->as.delivery->settlement=PN_REJECTED;o->as.endpoint->length=0;
                art_raise(art_delivery_error_ce,"Поддерживается только message-format=0","receive","amqp:not-implemented",PN_REJECTED,false);return;
            }
        }
        if(manual){o->as.endpoint->unsettled++;(void)pn_link_advance(o->as.endpoint->link);}
        else{
            pn_delivery_update(native_delivery,PN_ACCEPTED);art_delivery_record(delivery,native_delivery,"accepted",true,false,PN_ACCEPTED);pn_delivery_settle(native_delivery);
            delivery->as.delivery->delivery=NULL;delivery->as.delivery->settled=true;delivery->as.delivery->settlement=PN_ACCEPTED;
            ZVAL_COPY(&value,&delivery->refs[ART_REF_PAYLOAD]);zval_ptr_dtor(return_value);ZVAL_COPY_VALUE(return_value,&value);
        }
    }
    o->as.endpoint->length = 0;
    if (o->as.endpoint->capacity > 65536) { efree(o->as.endpoint->buffer); o->as.endpoint->buffer = NULL; o->as.endpoint->capacity = 0; }
}

/** Возвращает автоматически подтверждённый Message либо null при таймауте. */
PHP_METHOD(Artemis_Receiver, receive) { art_receive(INTERNAL_FUNCTION_PARAM_PASSTHRU, false); }
/** Возвращает Delivery для подтверждения после обработки либо null при таймауте. */
PHP_METHOD(Artemis_Receiver, receiveDelivery) { art_receive(INTERNAL_FUNCTION_PARAM_PASSTHRU, true); }


/** Создаёт проверенный снимок параметров; values содержит настройки TLS и лимитов. */
PHP_METHOD(Artemis_ConnectionOptions, __construct)
{
    zval *values = NULL, copied;
    ZEND_PARSE_PARAMETERS_START(0, 1)
        Z_PARAM_OPTIONAL
        Z_PARAM_ARRAY(values)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!values) array_init(&copied);
    else if (!art_options_copy(values, &copied)) { zval_ptr_dtor(&copied); return; }
#if PHP_VERSION_ID < 80000
    zend_update_property(art_options_ce, ZEND_THIS, "values", sizeof("values") - 1, &copied);
#else
    zend_update_property(art_options_ce, Z_OBJ_P(ZEND_THIS), "values", sizeof("values") - 1, &copied);
#endif
    zval_ptr_dtor(&copied);
}

/** Обслуживает сетевые события до timeoutMs; ноль означает неблокирующий проход. */
PHP_METHOD(Artemis_Connection, poll)
{
    zend_long timeout = 0;
    art_object *c;
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_START(0, 1)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(timeout)
    ZEND_PARSE_PARAMETERS_END();
    if (timeout < 0 || timeout > INT_MAX) { art_throw("Таймаут poll должен быть от 0 до 2147483647"); return; }
    if (!art_require(ART_OBJ(ZEND_THIS), &c)) return;
    art_operations_progress(c);
    if (!c->active || !c->as.connection->connection) RETURN_FALSE;
    wait.kind = ART_POLL;
    wait.object = c;
    if (art_pump(c, &wait, art_operations_timeout(c, timeout)) < 0) {
        /* PN_TRANSPORT_ERROR может прийти отдельным пакетом раньше PN_TRANSPORT_CLOSED. */
        if (c->failed || !c->as.connection->connection) art_disconnect(c);
        return;
    }
    art_operations_progress(c);
    RETURN_BOOL(wait.activity);
}

/** Возвращает независимо декодированное Message даже после закрытия транспорта. */
PHP_METHOD(Artemis_Delivery, getMessage)
{
    art_object *o = ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_NONE();
    if (Z_ISUNDEF(o->refs[ART_REF_PAYLOAD])) { art_throw("Delivery не инициализирован"); return; }
    if (o->as.delivery->outgoing) { art_message_snapshot(ART_OBJ(&o->refs[ART_REF_PAYLOAD]), return_value); return; }
    RETURN_ZVAL(&o->refs[ART_REF_PAYLOAD], 1, 0);
}

void art_delivery_finish(INTERNAL_FUNCTION_PARAMETERS, uint64_t outcome)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (o->as.delivery->outgoing) { art_throw("Исходящая Delivery доступна только для чтения"); return; }
    if (Z_ISUNDEF(o->refs[ART_REF_PARENT])) { art_throw("Delivery не инициализирован"); return; }
    if (o->as.delivery->transaction) { art_throw("Доставкой управляет активная Transaction"); return; }
    if (o->as.delivery->settled) {
        if (o->as.delivery->settlement != outcome) art_throw("Доставка уже завершена другим исходом");
        return;
    }
    if (!art_require(ART_OBJ(&o->refs[ART_REF_PARENT]), &c)) return;
    (void) c;
    art_settle_delivery(o, outcome);
}

/** Подтверждает обработанную доставку; повторный accept идемпотентен. */
PHP_METHOD(Artemis_Delivery, accept) { art_delivery_finish(INTERNAL_FUNCTION_PARAM_PASSTHRU, PN_ACCEPTED); }
/** Отклоняет доставку согласно политике брокера. */
PHP_METHOD(Artemis_Delivery, reject) { art_delivery_finish(INTERNAL_FUNCTION_PARAM_PASSTHRU, PN_REJECTED); }
/** Возвращает доставку для последующей обработки. */
PHP_METHOD(Artemis_Delivery, release) { art_delivery_finish(INTERNAL_FUNCTION_PARAM_PASSTHRU, PN_RELEASED); }


/** Передаёт ограниченное окно сообщений; возвращает результат каждой доставки в порядке входа. */
PHP_METHOD(Artemis_Sender, sendBatch)
{
    zval *messages = NULL, *message = NULL;
    art_object *c;
    art_wait wait = {0};
    size_t i = 0;
    int result;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ARRAY(messages)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_require(ART_OBJ(ZEND_THIS), &c)) return;
    wait.count = zend_hash_num_elements(Z_ARRVAL_P(messages));
    if (wait.count > 1024) { art_throw("В одном пакете допускается до 1024 сообщений"); return; }
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(messages), message) {
        ZVAL_DEREF(message);
        if (Z_TYPE_P(message) != IS_OBJECT || !instanceof_function(Z_OBJCE_P(message), art_message_ce)) {
            art_throw("Пакет должен содержать только Message"); return;
        }
    } ZEND_HASH_FOREACH_END();
    array_init(return_value);
    if (wait.count == 0) return;
    wait.items = ecalloc(wait.count, sizeof(*wait.items));
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(messages), message) {
        ZVAL_DEREF(message);
        wait.items[i].message = ART_OBJ(message); ZVAL_UNDEF(&wait.items[i].capture); i++;
    } ZEND_HASH_FOREACH_END();
    wait.kind = ART_BATCH; wait.object = ART_OBJ(ZEND_THIS);
    result = art_pump(c, &wait, c->as.connection->timeout);
    if (result == 0) art_raise(art_timeout_ce, "Истёк таймаут отправки пакета", "sendBatch", NULL, 0, wait.active > 0);
    for (i = 0; i < wait.count; i++) {
        art_batch_item *item = &wait.items[i];
        const char *outcome = item->invalid ? "not_sent" : !item->done ? (item->started ? "unknown" : "not_sent") :
            item->outcome == PN_ACCEPTED ? "accepted" : item->outcome == PN_REJECTED ? "rejected" :
            item->outcome == PN_RELEASED ? "released" : item->outcome == PN_MODIFIED ? "modified" : "unknown";
        zval row;
        array_init(&row);
        add_assoc_string(&row, "outcome", outcome);
        if (!Z_ISUNDEF(item->capture)) {
            zval copy;if(!item->done)art_delivery_failed(ART_OBJ(&item->capture),item->started);
            ZVAL_COPY(&copy,&item->capture);add_assoc_zval(&row,"delivery",&copy);zval_ptr_dtor(&item->capture);
        } else add_assoc_null(&row,"delivery");
        if (item->condition) add_assoc_str(&row, "conditionName", zend_string_copy(item->condition));
        else if (item->invalid) add_assoc_string(&row, "conditionName", "local:invalid-message");
        else add_assoc_null(&row, "conditionName");
        add_next_index_zval(return_value, &row);
        if (item->buffer) efree(item->buffer);
        if (item->condition) zend_string_release(item->condition);
    }
    efree(wait.items);
    if (EG(exception)) {
        zval exception;
        ZVAL_OBJ(&exception, EG(exception));
        art_write(art_exception_ce, &exception, "results", return_value);
    }
    if (result <= 0 && (c->failed || wait.active > 0 || wait.unknown)) art_disconnect(c);
}
