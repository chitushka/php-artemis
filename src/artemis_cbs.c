#include "artemis_core.h"
#include <time.h>

/* Секреты остаются только в памяти запроса; очистка выполняется и после ошибки Proton. */
static void art_cbs_wipe(char *bytes, size_t length)
{
    volatile unsigned char *cursor = (volatile unsigned char *) bytes;
    while (length--) *cursor++ = 0;
}

static bool art_cbs_property(pn_data_t *data, const char *key, zend_string *value)
{
    return pn_data_put_string(data, pn_bytes(strlen(key), key)) == 0 &&
        pn_data_put_string(data, pn_bytes(ZSTR_LEN(value), ZSTR_VAL(value))) == 0;
}

/* Корреляция обязательна: ACCEPTED запроса само по себе не подтверждает авторизацию. */
static bool art_cbs_response(pn_message_t *message, const char *id)
{
    pn_atom_t correlation = pn_message_get_correlation_id(message);
    pn_data_t *properties = pn_message_properties(message);
    int32_t status = 0;
    bool found = false;
    if (correlation.type != PN_STRING || correlation.u.as_bytes.size != strlen(id) ||
        memcmp(correlation.u.as_bytes.start, id, strlen(id)) != 0) return false;
    pn_data_rewind(properties);
    if (!pn_data_next(properties) || pn_data_type(properties) != PN_MAP || !pn_data_enter(properties)) return false;
    while (pn_data_next(properties)) {
        pn_bytes_t key;
        if (pn_data_type(properties) != PN_STRING) return false;
        key = pn_data_get_string(properties);
        if (!pn_data_next(properties)) return false;
        if (key.size == 11 && memcmp(key.start, "status-code", 11) == 0) {
            if (found || pn_data_type(properties) != PN_INT) return false;
            status = pn_data_get_int(properties); found = true;
        }
    }
    return found && status >= 200 && status < 300;
}

/** Обновляет токен ресурса через CBS; expiresAt задаётся в секундах Unix. */
PHP_METHOD(Artemis_Connection, putToken)
{
    zend_string *audience = NULL, *token = NULL, *type = NULL, *node = NULL;
    zend_long expires = 0;
    art_object *c, *receiver, *sender;
    zval session, inbound, outbound;
    pn_message_t *request = NULL, *response = NULL;
    pn_data_t *properties;
    pn_atom_t id;
    art_wait wait = {0};
    char identity[80], *encoded = NULL;
    size_t capacity = 0, size = 0;
    int result;
    bool success = false;
    ZEND_PARSE_PARAMETERS_START(4, 4)
        Z_PARAM_STR(audience)
        Z_PARAM_STR(token)
        Z_PARAM_STR(type)
        Z_PARAM_LONG(expires)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    ZVAL_UNDEF(&session); ZVAL_UNDEF(&inbound); ZVAL_UNDEF(&outbound);
    if (!art_require(ART_OBJ(ZEND_THIS), &c)) return;
    if (!art_option_bool(c, "tls") || !art_option_string(c, "saslMechanism") || strcmp(art_option_string(c, "saslMechanism"), "ANONYMOUS") != 0 ||
        !art_option_string(c, "routingType") || strcmp(art_option_string(c, "routingType"), "neutral") != 0) {
        art_throw("CBS требует TLS, явный SASL ANONYMOUS и routingType=neutral"); return;
    }
    if (!art_string(audience, false) || !art_string(token, false)) return;
    if (ZSTR_LEN(token) > 65536 || ZSTR_LEN(audience) > 4096 ||
        (!zend_string_equals_literal(type, "jwt") && !zend_string_equals_literal(type, "servicebus.windows.net:sastoken")) ||
        expires <= 0 || (uint64_t) expires > (uint64_t) INT64_MAX / 1000 || (uint64_t) expires <= (uint64_t) time(NULL)) {
        art_throw("Некорректный тип, размер или срок действия токена CBS"); return;
    }
    c->as.connection->cbs_used = true;
    art_session_create(ZEND_THIS, &session);
    if (EG(exception)) goto cleanup;
    node = zend_string_init("$cbs", 4, 0);
    art_link_create(&session, node, false, NULL, &inbound);
    if (EG(exception)) goto cleanup;
    art_link_create(&session, node, true, NULL, &outbound);
    if (EG(exception)) goto cleanup;
    receiver = ART_OBJ(&inbound); sender = ART_OBJ(&outbound);
    (void) snprintf(identity, sizeof(identity), "cbs-%llu", (unsigned long long) ++c->as.connection->sequence);
    request = pn_message(); response = pn_message();
    if (!request || !response) { art_throw("Не удалось выделить сообщение CBS"); goto cleanup; }
    memset(&id, 0, sizeof(id)); id.type = PN_STRING; id.u.as_bytes = pn_bytes(strlen(identity), identity);
    properties = pn_message_properties(request);
    if (pn_message_set_id(request, id) != 0 || pn_message_set_reply_to(request, pn_link_name(receiver->as.endpoint->link)) != 0 ||
        pn_message_set_address(request, "$cbs") != 0 || pn_data_put_string(pn_message_body(request), pn_bytes(ZSTR_LEN(token), ZSTR_VAL(token))) != 0 ||
        pn_data_put_map(properties) != 0 || !pn_data_enter(properties) ||
        pn_data_put_string(properties, pn_bytes(9, "operation")) != 0 || pn_data_put_string(properties, pn_bytes(9, "put-token")) != 0 ||
        !art_cbs_property(properties, "type", type) || !art_cbs_property(properties, "name", audience) ||
        pn_data_put_string(properties, pn_bytes(10, "expiration")) != 0 || pn_data_put_timestamp(properties, (pn_timestamp_t) expires * 1000) != 0 || !pn_data_exit(properties)) {
        art_throw("Не удалось подготовить запрос CBS"); goto cleanup;
    }
    pn_link_flow(receiver->as.endpoint->link, 1);
    if (!art_encode(request, c->as.connection->max_message, &encoded, &capacity, &size)) goto cleanup;
    wait.kind = ART_SEND; wait.object = sender; wait.bytes = encoded; wait.size = size;
    result = art_pump(c, &wait, c->as.connection->timeout);
    if (result <= 0) goto failed;
    memset(&wait, 0, sizeof(wait)); wait.kind = ART_RECEIVE; wait.object = receiver;
    result = art_pump(c, &wait, c->as.connection->timeout);
    if (result <= 0) goto failed;
    if (!art_wire_validate(receiver->as.endpoint->buffer, receiver->as.endpoint->length, 4096, 16) ||
        pn_message_decode(response, receiver->as.endpoint->buffer, receiver->as.endpoint->length) != 0 || !art_cbs_response(response, identity)) {
        art_raise(art_connection_error_ce, "CBS отклонил токен или вернул некорректный ответ", "authentication", NULL, 0, false); goto cleanup;
    }
    pn_delivery_update(wait.delivery, PN_ACCEPTED); pn_delivery_settle(wait.delivery);
    success = true;
    goto cleanup;
failed:
    if (!EG(exception)) art_raise(art_timeout_ce, "Истёк таймаут CBS", "authentication", NULL, 0, false);
cleanup:
    if (encoded) { art_cbs_wipe(encoded, capacity); efree(encoded); }
    if (request) pn_message_free(request);
    if (response) pn_message_free(response);
    if (node) zend_string_release(node);
    if (!Z_ISUNDEF(outbound)) zval_ptr_dtor(&outbound);
    if (!Z_ISUNDEF(inbound)) zval_ptr_dtor(&inbound);
    if (!Z_ISUNDEF(session)) zval_ptr_dtor(&session);
    if (!success) art_disconnect(c);
}
