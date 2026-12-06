#include "artemis_core.h"

/* Proton хранит поля пользовательского disposition как список без внешнего descriptor. */
static bool art_transaction_fields(pn_delivery_t *delivery, pn_data_t **fields, pn_bytes_t *id)
{
    *fields = pn_disposition_data(pn_delivery_remote(delivery));
    pn_data_rewind(*fields);
    if (!pn_data_next(*fields)) return false;
    if (pn_data_type(*fields) == PN_DESCRIBED) {
        if (!pn_data_enter(*fields) || !pn_data_next(*fields) || pn_data_type(*fields) != PN_ULONG ||
            pn_data_get_ulong(*fields) != pn_delivery_remote_state(delivery) || !pn_data_next(*fields)) return false;
    }
    if (pn_data_type(*fields) != PN_LIST || !pn_data_enter(*fields) || !pn_data_next(*fields)) return false;
    if (pn_data_type(*fields) != PN_BINARY) return false;
    *id = pn_data_get_binary(*fields);
    /* Artemis выдаёт UUID текстом из 36 байтов; идентификатор остаётся ограниченным и непрозрачным. */
    return id->size > 0 && id->size <= 256;
}

bool art_transaction_declared(pn_delivery_t *delivery, zend_string **id)
{
    pn_data_t *fields;
    pn_bytes_t bytes;
    if (!art_transaction_fields(delivery, &fields, &bytes)) return false;
    *id = zend_string_init(bytes.start, bytes.size, 0);
    return true;
}

uint64_t art_transaction_outcome(pn_delivery_t *delivery, zend_string *id)
{
    pn_data_t *fields;
    pn_bytes_t bytes;
    if (!art_transaction_fields(delivery, &fields, &bytes) || bytes.size != ZSTR_LEN(id) ||
        memcmp(bytes.start, ZSTR_VAL(id), bytes.size) != 0 || !pn_data_next(fields) ||
        pn_data_type(fields) != PN_DESCRIBED || !pn_data_enter(fields) || !pn_data_next(fields) ||
        pn_data_type(fields) != PN_ULONG) return 0;
    return pn_data_get_ulong(fields);
}

bool art_transaction_state(pn_delivery_t *delivery, zend_string *id, uint64_t outcome)
{
    pn_data_t *fields = pn_disposition_data(pn_delivery_local(delivery));
    pn_data_clear(fields);
    if (pn_data_put_list(fields) != 0 || !pn_data_enter(fields) ||
        pn_data_put_binary(fields, pn_bytes(ZSTR_LEN(id), ZSTR_VAL(id))) != 0) goto error;
    if (outcome && (pn_data_put_described(fields) != 0 || !pn_data_enter(fields) ||
        pn_data_put_ulong(fields, outcome) != 0 || pn_data_put_list(fields) != 0 || !pn_data_exit(fields))) goto error;
    if (!pn_data_exit(fields)) goto error;
    pn_delivery_update(delivery, 0x34);
    return true;
error:
    art_throw("Не удалось кодировать transactional-state");
    return false;
}

static bool art_transaction_require(art_object *o, art_object **c)
{
    if (!o->as.endpoint->transaction_id || o->as.endpoint->transaction_done) {
        art_throw("Транзакция не активна"); return false;
    }
    return art_require(o, c);
}

/* Declare/discharge используют тот же ограниченный цикл кредита и отправки, что и обычные сообщения. */
static bool art_transaction_control(art_object *o, bool declare, bool rollback)
{
    art_object *c;
    pn_message_t *message;
    pn_data_t *body;
    art_wait wait = {0};
    char *buffer = NULL;
    size_t capacity = 0, length = 0;
    int result;
    if (!art_require(o, &c)) return false;
    message = pn_message();
    if (!message) { art_throw("Не удалось выделить управляющее сообщение"); return false; }
    body = pn_message_body(message);
    if (pn_data_put_described(body) != 0 || !pn_data_enter(body) ||
        pn_data_put_ulong(body, declare ? 0x31 : 0x32) != 0 || pn_data_put_list(body) != 0 || !pn_data_enter(body) ||
        (!declare && (pn_data_put_binary(body, pn_bytes(ZSTR_LEN(o->as.endpoint->transaction_id), ZSTR_VAL(o->as.endpoint->transaction_id))) != 0 ||
            pn_data_put_bool(body, rollback) != 0)) || !pn_data_exit(body) || !pn_data_exit(body)) {
        pn_message_free(message); art_throw("Не удалось кодировать declare/discharge"); return false;
    }
    result = art_encode(message, ART_MAX_MESSAGE, &buffer, &capacity, &length);
    pn_message_free(message);
    if (!result) { if (buffer) efree(buffer); return false; }
    wait.kind = ART_SEND; wait.object = o; wait.bytes = buffer; wait.size = length;
    wait.expected = declare ? 0x33 : PN_ACCEPTED;
    result = art_pump(c, &wait, c->as.connection->timeout);
    efree(buffer);
    if (result <= 0) {
        bool unknown = wait.unknown || wait.delivery != NULL;
        if (result == 0) art_raise(art_timeout_ce, "Истёк таймаут управления транзакцией", declare ? "declare" : rollback ? "rollback" : "commit", NULL, 0, unknown);
        if (EG(exception) && instanceof_function(EG(exception)->ce, art_exception_ce)) {
            zval exception, phase;
            ZVAL_OBJ(&exception, EG(exception));
            ZVAL_STRING(&phase, declare ? "declare" : rollback ? "rollback" : "commit");
            art_write(art_exception_ce, &exception, "phase", &phase); zval_ptr_dtor(&phase);
        }
        /* После отказа discharge нельзя считать бизнес-результат определённым без ответа брокера. */
        if (unknown || c->failed) art_disconnect(c);
        o->failed = true;
        return false;
    }
    if (declare) o->as.endpoint->transaction_id = wait.declared_id;
    return true;
}

/** Открывает координатор AMQP и объявляет одну локальную транзакцию в сессии. */
PHP_METHOD(Artemis_Session, beginTransaction)
{
    art_object *s = ART_OBJ(ZEND_THIS), *c, *o;
    art_wait wait = {0};
    char name[80];
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_require(s, &c)) return;
    object_init_ex(return_value, art_transaction_ce);
    o = ART_OBJ(return_value);
    ZVAL_COPY(&o->refs[ART_REF_PARENT], ZEND_THIS);
    ZVAL_COPY(&o->refs[ART_REF_ROOT], &s->refs[ART_REF_PARENT]);
    array_init(&o->refs[ART_REF_PAYLOAD]);
    c->as.connection->sequence++;
    (void) snprintf(name, sizeof(name), "php-tx-%llu", (unsigned long long) c->as.connection->sequence);
    o->as.endpoint->link = pn_sender(s->as.endpoint->session, name);
    if (!o->as.endpoint->link) { art_throw("Не удалось выделить координатор транзакции"); return; }
    if (pn_terminus_set_type(pn_link_target(o->as.endpoint->link), PN_COORDINATOR) != 0 ||
        pn_data_put_symbol(pn_terminus_capabilities(pn_link_target(o->as.endpoint->link)), pn_bytes(23, "amqp:local-transactions")) != 0) {
        art_throw("Не удалось настроить координатор транзакции"); return;
    }
    pn_link_set_context(o->as.endpoint->link, o);
    pn_link_set_snd_settle_mode(o->as.endpoint->link, PN_SND_UNSETTLED);
    pn_link_open(o->as.endpoint->link); o->active = true;
    wait.kind = ART_LINK; wait.object = o;
    if (art_pump(c, &wait, c->as.connection->timeout) <= 0) {
        if (!EG(exception)) art_raise(art_timeout_ce, "Истёк таймаут координатора", "declare", NULL, 0, false);
        return;
    }
    (void) art_transaction_control(o, true, false);
}

/** Отправляет сообщение в транзакции; доступность сообщения наступает после commit. */
PHP_METHOD(Artemis_Transaction, send)
{
    zval *sender = NULL, *message = NULL;
    zval capture;
    art_object *o = ART_OBJ(ZEND_THIS), *c, *sender_c;
    art_wait wait = {0};
    char *buffer = NULL;
    size_t capacity = 0, length = 0;
    int result;
    ZEND_PARSE_PARAMETERS_START(2, 2)
        Z_PARAM_OBJECT_OF_CLASS(sender, art_sender_ce)
        Z_PARAM_OBJECT_OF_CLASS(message, art_message_ce)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_transaction_require(o, &c) || !art_require(ART_OBJ(sender), &sender_c)) return;
    if (Z_OBJ(ART_OBJ(sender)->refs[ART_REF_PARENT]) != Z_OBJ(o->refs[ART_REF_PARENT])) {
        art_throw("Транзакционная отправка требует Sender той же Session"); return;
    }
    if (!art_message_encode(ART_OBJ(message), c->as.connection->max_message, &buffer, &capacity, &length)) {
        if (buffer) efree(buffer);
        return;
    }
    wait.kind = ART_SEND; wait.object = ART_OBJ(sender); wait.bytes = buffer; wait.size = length;
    art_delivery_prepare(sender,ART_OBJ(message),&capture);wait.capture=ART_OBJ(&capture);
    wait.transaction_id = o->as.endpoint->transaction_id;
    result = art_pump(c, &wait, c->as.connection->timeout);
    efree(buffer);
    if (result <= 0) {
        bool unknown = wait.unknown || wait.delivery != NULL;
        art_delivery_failed(wait.capture,unknown);
        o->failed = true;
        if (unknown || c->failed) art_disconnect(c);
        if (result == 0) art_raise(art_timeout_ce, "Истёк таймаут транзакционной отправки", "transaction-send", NULL, 0, unknown);
    }
    zval_ptr_dtor(&capture);
}

/** Привязывает подтверждение к транзакции; Delivery удерживается до commit/rollback. */
PHP_METHOD(Artemis_Transaction, accept)
{
    zval *delivery = NULL, copy;
    art_object *o = ART_OBJ(ZEND_THIS), *d, *receiver, *c, *delivery_c;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(delivery, art_delivery_ce)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_transaction_require(o, &c)) return;
    d = ART_OBJ(delivery);
    if (d->as.delivery->settled || Z_ISUNDEF(d->refs[ART_REF_PARENT])) { art_throw("Доставка уже завершена или не инициализирована"); return; }
    if (d->as.delivery->transaction == o) return;
    if (d->as.delivery->transaction) { art_throw("Доставка принадлежит другой транзакции"); return; }
    receiver = ART_OBJ(&d->refs[ART_REF_PARENT]);
    if (!art_require(receiver, &delivery_c)) return;
    if (Z_OBJ(receiver->refs[ART_REF_PARENT]) != Z_OBJ(o->refs[ART_REF_PARENT])) {
        art_throw("Транзакционное подтверждение требует Delivery той же Session"); return;
    }
    if (!art_transaction_state(d->as.delivery->delivery, o->as.endpoint->transaction_id, PN_ACCEPTED)) return;
    d->as.delivery->transaction = o;
    ZVAL_COPY(&copy, delivery);
    add_next_index_zval(&o->refs[ART_REF_PAYLOAD], &copy);
}

/* После rollback сообщения явно освобождаются для повторной обработки. */
static void art_transaction_deliveries(art_object *o, bool committed)
{
    zval *value;
    if (Z_ISUNDEF(o->refs[ART_REF_PAYLOAD])) return;
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL(o->refs[ART_REF_PAYLOAD]), value) {
        art_object *delivery = ART_OBJ(value);
        if (!delivery->as.delivery) continue;
        delivery->as.delivery->transaction = NULL;
        art_settle_delivery(delivery, committed ? PN_ACCEPTED : PN_RELEASED);
    } ZEND_HASH_FOREACH_END();
    zend_hash_clean(Z_ARRVAL(o->refs[ART_REF_PAYLOAD]));
}

static void art_transaction_finish(INTERNAL_FUNCTION_PARAMETERS, bool rollback)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (!art_transaction_require(o, &c)) return;
    if (!art_transaction_control(o, false, rollback)) return;
    art_transaction_deliveries(o, !rollback);
    o->as.endpoint->transaction_done = true;
    pn_link_close(o->as.endpoint->link); o->active = false;
}

/** Подтверждает локальную транзакцию; потеря ответа не допускает автоматического повтора. */
PHP_METHOD(Artemis_Transaction, commit) { art_transaction_finish(INTERNAL_FUNCTION_PARAM_PASSTHRU, false); }
/** Откатывает отправки и освобождает принятые в транзакцию Delivery. */
PHP_METHOD(Artemis_Transaction, rollback) { art_transaction_finish(INTERNAL_FUNCTION_PARAM_PASSTHRU, true); }
/** Возвращает локальное состояние транзакции без сетевого ожидания. */
PHP_METHOD(Artemis_Transaction, isActive)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    ZEND_PARSE_PARAMETERS_NONE();
    if (Z_ISUNDEF(o->refs[ART_REF_PARENT])) RETURN_FALSE;
    c = art_connection_of(o);
    RETURN_BOOL(c && c->active && !c->failed && o->active && !o->failed &&
        o->as.endpoint->transaction_id && !o->as.endpoint->transaction_done);
}

/* Деструктор не ждёт: уничтожение транспорта гарантирует откат незавершённой локальной транзакции. */
void art_transaction_abandon(art_object *o)
{
    art_object *c;
    if (Z_ISUNDEF(o->refs[ART_REF_ROOT]) || o->as.endpoint->transaction_done) return;
    c = ART_OBJ(&o->refs[ART_REF_ROOT]);
    if (c->as.connection && c->active) art_disconnect(c);
    art_transaction_deliveries(o, false);
}
