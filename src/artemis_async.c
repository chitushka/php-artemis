#include "artemis_core.h"

/* Список соединения заимствует указатели: сама Operation удерживает endpoint и корень для GC. */
static void art_operation_complete(art_operation_state *state)
{
    art_object *o = state->owner;
    if (state->linked) {
        art_object *c = ART_OBJ(&o->refs[ART_REF_ROOT]);
        if (c->as.connection) {
            art_operation_state **cursor = &c->as.connection->operations;
            while (*cursor && *cursor != state) cursor = &(*cursor)->next;
            if (*cursor) *cursor = state->next;
            if (c->as.connection->operation_count) c->as.connection->operation_count--;
        }
        if (ART_OBJ(&o->refs[ART_REF_PARENT])->as.endpoint)
            ART_OBJ(&o->refs[ART_REF_PARENT])->as.endpoint->operation = NULL;
        state->linked = false;
    }
    state->complete = true;
    if (state->buffer) { efree(state->buffer); state->buffer = NULL; }
    if (Z_ISUNDEF(o->refs[ART_REF_PAYLOAD])) ZVAL_NULL(&o->refs[ART_REF_PAYLOAD]);
}

/* Отложенная ошибка создаётся без изменения EG(exception), включая путь из деструктора. */
static void art_operation_error(art_operation_state *state, zend_class_entry *ce,
    const char *message, const char *phase, bool unknown)
{
    zval *exception = &state->owner->refs[ART_REF_PAYLOAD], value;
    if (!Z_ISUNDEF_P(exception)) zval_ptr_dtor(exception);
    object_init_ex(exception, ce);
    ZVAL_STRING(&value, message); art_write(zend_ce_exception, exception, "message", &value);
    art_write(art_exception_ce, exception, "remoteDescription", &value); zval_ptr_dtor(&value);
    ZVAL_STRING(&value, phase); art_write(art_exception_ce, exception, "phase", &value); zval_ptr_dtor(&value);
    ZVAL_BOOL(&value, unknown); art_write(art_exception_ce, exception, "outcomeUnknown", &value);
    state->error = true;
    art_delivery_failed(state->wait.capture,unknown);
}

static void art_operation_capture(art_operation_state *state)
{
    zval *payload = &state->owner->refs[ART_REF_PAYLOAD];
    if (!Z_ISUNDEF_P(payload)) zval_ptr_dtor(payload);
    ZVAL_OBJ(payload, EG(exception));
    Z_ADDREF_P(payload);
    zend_clear_exception();
    state->error = true;
    art_delivery_failed(state->wait.capture,state->wait.delivery!=NULL || state->wait.unknown);
}

void art_operations_disconnect(art_object *c)
{
    while (c->as.connection->operations) {
        art_operation_state *state = c->as.connection->operations;
        bool unknown = state->wait.kind == ART_SEND && (state->wait.delivery || state->wait.unknown);
        state->wait.delivery = NULL;
        art_operation_error(state, art_connection_error_ce, "Соединение закрыто до завершения Operation", "async", unknown);
        art_operation_complete(state);
    }
}

/* Продвижение не выполняет пользовательские callbacks и не ждёт готовности транспорта. */
void art_operations_progress(art_object *c)
{
    art_operation_state *state = c->as.connection->operations;
    if (EG(exception)) return;
    while (state) {
        art_operation_state *next = state->next;
        int result = art_progress(c, &state->wait);
        bool expired = (uint64_t) pn_proactor_now_64() - state->started >= (uint64_t) state->timeout;
        bool disconnect = false;
        if (result > 0) {
            if (state->wait.kind == ART_RECEIVE)
                art_receive_result(&state->owner->refs[ART_REF_PARENT], state->wait.delivery, true, &state->owner->refs[ART_REF_PAYLOAD]);
            if (EG(exception)) art_operation_capture(state);
            art_operation_complete(state);
        } else if (result < 0 || EG(exception) || expired) {
            bool unknown = state->wait.kind == ART_SEND && (state->wait.delivery || state->wait.unknown);
            if (EG(exception)) art_operation_capture(state);
            else if (result < 0) art_operation_error(state, c->failed ? art_connection_error_ce : art_link_error_ce,
                art_error_text(c->failed ? c : state->wait.object), "async", unknown);
            else if (state->wait.kind == ART_SEND) art_operation_error(state, art_timeout_ce,
                "Истёк таймаут sendAsync", "sendAsync", unknown);
            disconnect = unknown || c->failed;
            state->wait.delivery = NULL;
            art_operation_complete(state);
        }
        if (disconnect) { art_disconnect(c); return; }
        state = next;
    }
}

zend_long art_operations_timeout(art_object *c, zend_long timeout)
{
    art_operation_state *state;
    uint64_t now = (uint64_t) pn_proactor_now_64();
    if (!timeout) return 0;
    for (state = c->as.connection->operations; state; state = state->next) {
        uint64_t elapsed = now - state->started;
        zend_long remaining = elapsed >= (uint64_t) state->timeout ? 1 : state->timeout - (zend_long) elapsed;
        if (remaining < timeout) timeout = remaining;
    }
    return timeout;
}

static art_operation_state *art_operation_create(zval *endpoint, art_object *c, zend_long timeout, zval *output)
{
    art_object *o;
    art_operation_state *state;
    if (c->as.connection->operation_count >= c->as.connection->max_unsettled) {
        art_throw("Достигнут лимит ожидающих Operation"); return NULL;
    }
    object_init_ex(output, art_operation_ce); o = ART_OBJ(output); state = o->as.operation;
    ZVAL_COPY(&o->refs[ART_REF_PARENT], endpoint);
    ZVAL_COPY(&o->refs[ART_REF_ROOT], &ART_OBJ(endpoint)->refs[ART_REF_ROOT]);
    state->owner = o; state->timeout = timeout; state->started = (uint64_t) pn_proactor_now_64();
    state->next = c->as.connection->operations; c->as.connection->operations = state;
    c->as.connection->operation_count++; state->linked = true;
    ART_OBJ(endpoint)->as.endpoint->operation = state;
    state->wait.object = ART_OBJ(endpoint);
    return state;
}

/** Начинает отправку без ожидания кредита и исхода; продвижение выполняет Connection::poll. */
PHP_METHOD(Artemis_Sender, sendAsync)
{
    zval *message = NULL;
    art_object *c;
    art_operation_state *state;
    char *buffer = NULL;
    size_t capacity = 0, length = 0;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(message, art_message_ce)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_require(ART_OBJ(ZEND_THIS), &c)) return;
    if (!art_message_encode(ART_OBJ(message), c->as.connection->max_message, &buffer, &capacity, &length)) {
        if (buffer) efree(buffer);
        return;
    }
    state = art_operation_create(ZEND_THIS, c, c->as.connection->timeout, return_value);
    if (!state) { efree(buffer); return; }
    art_delivery_prepare(ZEND_THIS,ART_OBJ(message),&ART_OBJ(return_value)->refs[ART_REF_CAPTURE]);
    state->wait.capture=ART_OBJ(&ART_OBJ(return_value)->refs[ART_REF_CAPTURE]);
    state->buffer = buffer; state->wait.kind = ART_SEND; state->wait.bytes = buffer; state->wait.size = length;
}

/** Начинает ручной приём; результатом Operation будет Delivery либо null при таймауте. */
PHP_METHOD(Artemis_Receiver, receiveAsync)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    art_operation_state *state;
    zend_long timeout = 0;
    zend_bool timeout_is_null = 1;
    size_t target;
    int current;
    if (zend_parse_parameters(ZEND_NUM_ARGS(), "|l!", &timeout, &timeout_is_null) == FAILURE) return;
    if (!art_require(o, &c)) return;
    if (timeout_is_null) timeout = c->as.connection->timeout;
    if (!art_timeout(timeout)) return;
    if (o->as.endpoint->unsettled >= c->as.connection->max_unsettled) { art_throw("Достигнут лимит неподтверждённых доставок"); return; }
    state = art_operation_create(ZEND_THIS, c, timeout, return_value);
    if (!state) return;
    state->wait.kind = ART_RECEIVE;
    target = c->as.connection->max_unsettled - o->as.endpoint->unsettled;
    if (target > (size_t) c->as.connection->prefetch) target = (size_t) c->as.connection->prefetch;
    current = pn_link_credit(o->as.endpoint->link) + pn_link_queued(o->as.endpoint->link);
    if (current >= 0 && (size_t) current < target) pn_link_flow(o->as.endpoint->link, (int) target - current);
}

/** Проверяет готовность без выполнения сетевого ввода-вывода. */
PHP_METHOD(Artemis_Operation, isComplete)
{
    ZEND_PARSE_PARAMETERS_NONE();
    RETURN_BOOL(ART_OBJ(ZEND_THIS)->as.operation->complete);
}

/** Возвращает сохранённый результат либо выбрасывает сохранённую ошибку; сеть не обслуживается. */
PHP_METHOD(Artemis_Operation, getResult)
{
    art_object *o = ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_NONE();
    if (!o->as.operation->complete) { art_throw("Operation ещё не завершена; вызовите Connection::poll"); return; }
    if (o->as.operation->error) {
        zval exception;
        ZVAL_COPY(&exception, &o->refs[ART_REF_PAYLOAD]);
        zend_throw_exception_object(&exception);
        return;
    }
    RETURN_ZVAL(&o->refs[ART_REF_PAYLOAD], 1, 0);
}

static void art_operation_cancel(art_object *o)
{
    art_operation_state *state = o->as.operation;
    art_object *c;
    bool unknown;
    if (!state->linked || state->complete) return;
    c = ART_OBJ(&o->refs[ART_REF_ROOT]);
    unknown = state->wait.kind == ART_SEND && (state->wait.delivery || state->wait.unknown);
    art_operation_error(state, art_delivery_error_ce, "Operation отменена", "cancel", unknown);
    state->wait.delivery = NULL;
    art_operation_complete(state);
    if (unknown) art_disconnect(c);
}

/** Отменяет ожидание; начатая отправка требует закрытия соединения с неизвестным исходом. */
PHP_METHOD(Artemis_Operation, cancel)
{
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    art_operation_cancel(ART_OBJ(ZEND_THIS));
}

void art_operation_free(art_object *o)
{
    art_operation_cancel(o);
    efree(o->as.operation); o->as.operation = NULL;
}

/* При сборке цикла endpoint может освобождаться раньше удерживающей его Operation. */
void art_endpoint_operation_free(art_object *o)
{
    art_operation_cancel(o->as.endpoint->operation->owner);
}
