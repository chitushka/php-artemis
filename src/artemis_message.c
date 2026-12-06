#include "artemis_core.h"


bool art_body(pn_message_t *message, zend_string *body)
{
    pn_data_t *data = pn_message_body(message);
    if (ZSTR_LEN(body) > ART_MAX_MESSAGE) {
        art_throw("Тело сообщения превышает 16 МиБ");
        return false;
    }
    pn_data_clear(data);
    if (pn_message_set_inferred(message, true) != 0 ||
        pn_data_put_binary(data, pn_bytes(ZSTR_LEN(body), ZSTR_VAL(body))) != 0) {
        art_throw("Не удалось установить тело сообщения");
        return false;
    }
    return true;
}

/** Создаёт сообщение с бинарным телом body, по умолчанию пустым. */
PHP_METHOD(Artemis_Message, __construct)
{
    zend_string *body = NULL;
    ZEND_PARSE_PARAMETERS_START(0, 1)
        Z_PARAM_OPTIONAL
        Z_PARAM_STR(body)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (body && art_body(ART_OBJ(ZEND_THIS)->as.message, body) && !art_message_patch(ART_OBJ(ZEND_THIS), 0x75, -1)) art_throw("Не удалось обновить тело");
}

/** Заменяет бинарное тело body; возвращает текущее сообщение. */
PHP_METHOD(Artemis_Message, setBody)
{
    zend_string *body = NULL;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_STR(body)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (art_body(ART_OBJ(ZEND_THIS)->as.message, body) && art_message_patch(ART_OBJ(ZEND_THIS), 0x75, -1)) RETURN_ZVAL(ZEND_THIS, 1, 0);
}

/** Возвращает тело AMQP DATA либо строковое AMQP VALUE без изменения байтов. */
PHP_METHOD(Artemis_Message, getBody)
{
    pn_data_t *data;
    pn_bytes_t bytes;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_single_body(ART_OBJ(ZEND_THIS)) || !art_message_native(ART_OBJ(ZEND_THIS))) return;
    data = pn_message_body(ART_OBJ(ZEND_THIS)->as.message);
    pn_data_rewind(data);
    if (!pn_data_next(data)) RETURN_EMPTY_STRING();
    if (pn_data_type(data) == PN_BINARY) bytes = pn_data_get_binary(data);
    else if (pn_data_type(data) == PN_STRING) bytes = pn_data_get_string(data);
    else {
        art_throw("Поддерживается только бинарное или строковое тело AMQP");
        return;
    }
    RETVAL_STRINGL(bytes.start ? bytes.start : "", bytes.size);
    if (pn_data_next(data)) {
        art_throw("Многосекционное тело не поддерживается");
    }
}

int art_put_scalar(pn_data_t *data, zval *value)
{
    ZVAL_DEREF(value);
    switch (Z_TYPE_P(value)) {
        case IS_NULL: return pn_data_put_null(data);
        case IS_TRUE: return pn_data_put_bool(data, true);
        case IS_FALSE: return pn_data_put_bool(data, false);
        case IS_LONG: return pn_data_put_long(data, (int64_t) Z_LVAL_P(value));
        case IS_DOUBLE: return pn_data_put_double(data, Z_DVAL_P(value));
        case IS_STRING:
            if (!art_utf8_validate(Z_STRVAL_P(value), Z_STRLEN_P(value))) return PN_ARG_ERR;
            return pn_data_put_string(data, pn_bytes(Z_STRLEN_P(value), Z_STRVAL_P(value)));
        case IS_OBJECT: {
            pn_atom_t atom;
            if (!instanceof_function(Z_OBJCE_P(value), art_value_ce) || !art_atom_from_value(value, &atom)) return PN_ARG_ERR;
            if (atom.type == PN_ULONG) return pn_data_put_ulong(data, atom.u.as_ulong);
            if (atom.type == PN_UUID) return pn_data_put_uuid(data, atom.u.as_uuid);
            if (atom.type == PN_BINARY) return pn_data_put_binary(data, atom.u.as_bytes);
            return pn_data_put_string(data, atom.u.as_bytes);
        }
        default: return PN_ARG_ERR;
    }
}

/** Заменяет application-properties массивом строковых ключей и скалярных значений; возвращает Message. */
PHP_METHOD(Artemis_Message, setProperties)
{
    zval *values = NULL, *value = NULL;
    zend_string *key;
    pn_data_t *temporary;
    int code = 0;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ARRAY(values)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (!art_message_legacy_size(values)) return;
    temporary = pn_data(0);
    if (zend_hash_num_elements(Z_ARRVAL_P(values)) > 1024) { art_throw("Слишком много application-properties"); if (temporary) pn_data_free(temporary); return; }
    if (!temporary) {
        art_throw("Не удалось выделить свойства сообщения");
        return;
    }
    code = pn_data_put_map(temporary);
    if (code == 0 && !pn_data_enter(temporary)) code = PN_ERR;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(values), key, value) {
        if (code != 0) break;
        if (key == NULL || ZSTR_LEN(key) == 0 || memchr(ZSTR_VAL(key), '\0', ZSTR_LEN(key)) || !art_utf8_validate(ZSTR_VAL(key), ZSTR_LEN(key))) {
            code = PN_ARG_ERR;
            break;
        }
        code = pn_data_put_string(temporary, pn_bytes(ZSTR_LEN(key), ZSTR_VAL(key)));
        if (code == 0) code = art_put_scalar(temporary, value);
    } ZEND_HASH_FOREACH_END();
    if (code == 0 && !pn_data_exit(temporary)) code = PN_ERR;
    if (code == 0) code = pn_data_copy(pn_message_properties(ART_OBJ(ZEND_THIS)->as.message), temporary);
    pn_data_free(temporary);
    if (code != 0) {
        art_throw("Свойства должны иметь непустые строковые ключи и значения string/int/float/bool/null");
        return;
    }
    if (!art_message_patch(ART_OBJ(ZEND_THIS), 0x74, -1)) { art_throw("Не удалось обновить application-properties"); return; }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}

bool art_get_scalar(pn_data_t *data, zval *value)
{
    pn_bytes_t bytes;
    int64_t signed_value;
    uint64_t unsigned_value;
    switch (pn_data_type(data)) {
        case PN_NULL: ZVAL_NULL(value); return true;
        case PN_BOOL: ZVAL_BOOL(value, pn_data_get_bool(data)); return true;
        case PN_BYTE: signed_value = pn_data_get_byte(data); break;
        case PN_SHORT: signed_value = pn_data_get_short(data); break;
        case PN_INT: signed_value = pn_data_get_int(data); break;
        case PN_LONG: signed_value = pn_data_get_long(data); break;
        case PN_UBYTE: unsigned_value = pn_data_get_ubyte(data); goto unsigned_number;
        case PN_USHORT: unsigned_value = pn_data_get_ushort(data); goto unsigned_number;
        case PN_UINT: unsigned_value = pn_data_get_uint(data); goto unsigned_number;
        case PN_ULONG:
            unsigned_value = pn_data_get_ulong(data);
unsigned_number:
            if (unsigned_value > (uint64_t) ZEND_LONG_MAX) {
                pn_atom_t atom;
                memset(&atom, 0, sizeof(atom)); atom.type = PN_ULONG; atom.u.as_ulong = unsigned_value;
                return art_atom_to_value(atom, value);
            }
            ZVAL_LONG(value, (zend_long) unsigned_value);
            return true;
        case PN_FLOAT: ZVAL_DOUBLE(value, pn_data_get_float(data)); return true;
        case PN_DOUBLE: ZVAL_DOUBLE(value, pn_data_get_double(data)); return true;
        case PN_STRING: bytes = pn_data_get_string(data); goto string_value;
        case PN_BINARY: case PN_UUID: {
            pn_atom_t atom = pn_data_get_atom(data);
            return art_atom_to_value(atom, value);
        }
        case PN_SYMBOL:
            bytes = pn_data_get_symbol(data);
string_value:
            ZVAL_STRINGL(value, bytes.start ? bytes.start : "", bytes.size);
            return true;
        default: return false;
    }
    if (signed_value < ZEND_LONG_MIN || signed_value > ZEND_LONG_MAX) return false;
    ZVAL_LONG(value, (zend_long) signed_value);
    return true;
}

/* Автоматическое подтверждение допустимо только после проверки доступности всех значений. */
bool art_automatic_message(pn_message_t *message)
{
    pn_data_t *body = pn_message_body(message), *properties = pn_message_properties(message);
    pn_data_t *annotations = pn_message_annotations(message);
    zval value;
    size_t budget = 4096;
    bool valid;
    pn_data_rewind(body);
    if (pn_data_next(body) &&
        ((pn_data_type(body) != PN_BINARY && pn_data_type(body) != PN_STRING) || pn_data_next(body))) return false;
    pn_data_rewind(properties);
    if (pn_data_next(properties)) {
        if (pn_data_type(properties) != PN_MAP || !pn_data_enter(properties)) return false;
        while (pn_data_next(properties)) {
            if (pn_data_type(properties) != PN_STRING || !pn_data_next(properties)) return false;
            ZVAL_UNDEF(&value);
            valid = art_get_scalar(properties, &value);
            if (!Z_ISUNDEF(value)) zval_ptr_dtor(&value);
            if (!valid) return false;
        }
        if (!pn_data_exit(properties)) return false;
    }
    pn_data_rewind(annotations);
    if (pn_data_next(annotations)) {
        ZVAL_UNDEF(&value);
        valid = art_get_node(annotations, &value, 0, &budget);
        if (!Z_ISUNDEF(value)) zval_ptr_dtor(&value);
        if (!valid) return false;
    }
    return !EG(exception);
}

/** Возвращает application-properties в виде массива, сохраняя типы скаляров. */
PHP_METHOD(Artemis_Message, getProperties)
{
    pn_data_t *data;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    data = pn_message_properties(ART_OBJ(ZEND_THIS)->as.message);
    array_init(return_value);
    pn_data_rewind(data);
    if (!pn_data_next(data)) return;
    if (pn_data_type(data) != PN_MAP || !pn_data_enter(data)) {
        art_throw("Некорректная карта application-properties");
        return;
    }
    while (pn_data_next(data)) {
        pn_bytes_t bytes;
        zend_string *key;
        zval value;
        if (pn_data_type(data) != PN_STRING) {
            art_throw("Ключ application-properties должен быть строкой");
            return;
        }
        bytes = pn_data_get_string(data);
        key = zend_string_init(bytes.start ? bytes.start : "", bytes.size, 0);
        if (!pn_data_next(data) || !art_get_scalar(data, &value)) {
            zend_string_release(key);
            art_throw("Неподдерживаемый тип или значение свойства вне диапазона PHP int");
            return;
        }
        zend_hash_update(Z_ARRVAL_P(return_value), key, &value);
        zend_string_release(key);
    }
    (void) pn_data_exit(data);
}

/** Устанавливает durable, priority (0–255), ttl (мс); возвращает текущее Message. */
PHP_METHOD(Artemis_Message, setHeaders)
{
    zval *values = NULL, *value = NULL;
    zend_string *key;
    pn_message_t *message = ART_OBJ(ZEND_THIS)->as.message;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ARRAY(values)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(values), key, value) {
        ZVAL_DEREF(value);
        if (key && zend_string_equals_literal(key, "durable") &&
            (Z_TYPE_P(value) == IS_TRUE || Z_TYPE_P(value) == IS_FALSE)) continue;
        if (key && zend_string_equals_literal(key, "priority") && Z_TYPE_P(value) == IS_LONG &&
            Z_LVAL_P(value) >= 0 && Z_LVAL_P(value) <= 255) continue;
        if (key && zend_string_equals_literal(key, "ttl") && Z_TYPE_P(value) == IS_LONG &&
            Z_LVAL_P(value) >= 0 && (uint64_t) Z_LVAL_P(value) <= UINT32_MAX) continue;
        art_throw("Допустимые заголовки: durable (bool), priority (0–255), ttl (0–4294967295 мс)");
        return;
    } ZEND_HASH_FOREACH_END();
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(values), key, value) {
        ZVAL_DEREF(value);
        if (zend_string_equals_literal(key, "durable")) (void) pn_message_set_durable(message, Z_TYPE_P(value) == IS_TRUE);
        else if (zend_string_equals_literal(key, "priority")) (void) pn_message_set_priority(message, (uint8_t) Z_LVAL_P(value));
        else (void) pn_message_set_ttl(message, (pn_millis_t) Z_LVAL_P(value));
        if (!art_message_patch(ART_OBJ(ZEND_THIS), 0x70, zend_string_equals_literal(key, "durable") ? 0 : zend_string_equals_literal(key, "priority") ? 1 : 2)) { art_throw("Не удалось обновить header"); return; }
    } ZEND_HASH_FOREACH_END();
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}

/** Возвращает durable, priority и ttl сообщения в виде массива. */
PHP_METHOD(Artemis_Message, getHeaders)
{
    pn_message_t *message = ART_OBJ(ZEND_THIS)->as.message;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
#if SIZEOF_ZEND_LONG == 4
    if ((uint64_t) pn_message_get_ttl(message) > (uint64_t) ZEND_LONG_MAX) {
        art_throw("TTL находится вне диапазона PHP int");
        return;
    }
#endif
    array_init(return_value);
    add_assoc_bool(return_value, "durable", pn_message_is_durable(message));
    add_assoc_long(return_value, "priority", pn_message_get_priority(message));
    add_assoc_long(return_value, "ttl", (zend_long) pn_message_get_ttl(message));
}

void art_set_field(INTERNAL_FUNCTION_PARAMETERS, int field)
{
    zend_string *value = NULL;
    pn_message_t *message = ART_OBJ(ZEND_THIS)->as.message;
    pn_atom_t atom;
    int code;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_STR(value)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (!art_string(value, true)) return;
    if (!art_utf8_validate(ZSTR_VAL(value), ZSTR_LEN(value))) { art_throw("Значение должно быть корректной строкой UTF-8"); return; }
    memset(&atom, 0, sizeof(atom));
    atom.type = PN_STRING;
    atom.u.as_bytes = pn_bytes(ZSTR_LEN(value), ZSTR_VAL(value));
    if (field == 0) code = pn_message_set_subject(message, ZSTR_VAL(value));
    else if (field == 1) code = pn_message_set_content_type(message, ZSTR_VAL(value));
    else if (field == 2) code = pn_message_set_id(message, atom);
    else if (field == 3) code = pn_message_set_correlation_id(message, atom);
    else if (field == 4) code = pn_message_set_address(message, ZSTR_VAL(value));
    else code = pn_message_set_reply_to(message, ZSTR_VAL(value));
    if (code != 0) {
        art_throw("Не удалось задать стандартное свойство сообщения");
        return;
    }
    if (!art_message_patch(ART_OBJ(ZEND_THIS), 0x73, field == 0 ? 3 : field == 1 ? 6 : field == 2 ? 0 : field == 3 ? 5 : field == 4 ? 2 : 4)) { art_throw("Не удалось обновить properties"); return; }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}

void art_get_field(INTERNAL_FUNCTION_PARAMETERS, int field)
{
    pn_message_t *message = ART_OBJ(ZEND_THIS)->as.message;
    pn_atom_t atom;
    const char *text;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if ((field < 2 || field > 3) && !art_message_cstring(ART_OBJ(ZEND_THIS), field == 0 ? 3 : field == 1 ? 6 : field == 4 ? 2 : 4)) return;
    if (field < 2 || field > 3) {
        text = field == 0 ? pn_message_get_subject(message) : field == 1 ? pn_message_get_content_type(message) :
            field == 4 ? pn_message_get_address(message) : pn_message_get_reply_to(message);
        if (text) RETURN_STRING(text);
        RETURN_NULL();
    }
    atom = field == 2 ? pn_message_get_id(message) : pn_message_get_correlation_id(message);
    if (atom.type == PN_NULL) RETURN_NULL();
    if (atom.type != PN_STRING) {
        art_throw("Поддерживаются только строковые идентификаторы сообщений");
        return;
    }
    RETURN_STRINGL(atom.u.as_bytes.start ? atom.u.as_bytes.start : "", atom.u.as_bytes.size);
}

/** Устанавливает subject из строки value; возвращает Message. */
PHP_METHOD(Artemis_Message, setSubject) { art_set_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 0); }
/** Возвращает subject либо null при отсутствии. */
PHP_METHOD(Artemis_Message, getSubject) { art_get_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 0); }
/** Устанавливает content-type из строки value; возвращает Message. */
PHP_METHOD(Artemis_Message, setContentType) { art_set_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 1); }
/** Возвращает content-type либо null при отсутствии. */
PHP_METHOD(Artemis_Message, getContentType) { art_get_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 1); }
/** Устанавливает строковый message-id value; возвращает Message. */
PHP_METHOD(Artemis_Message, setMessageId) { art_set_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 2); }
/** Возвращает строковый message-id либо null при отсутствии. */
PHP_METHOD(Artemis_Message, getMessageId) { art_get_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 2); }
/** Устанавливает строковый correlation-id value; возвращает Message. */
PHP_METHOD(Artemis_Message, setCorrelationId) { art_set_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 3); }
/** Возвращает строковый correlation-id либо null при отсутствии. */
PHP_METHOD(Artemis_Message, getCorrelationId) { art_get_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 3); }

int art_put_node(pn_data_t *data, zval *value, unsigned depth, size_t *budget, bool map)
{
    zend_string *key;
    zend_ulong index, expected = 0;
    zval *child;
    int code;
    if (depth > 16 || *budget == 0) return PN_ARG_ERR;
    (*budget)--;
    ZVAL_DEREF(value);
    if (Z_TYPE_P(value) != IS_ARRAY) return art_put_scalar(data, value);
    if (!map) {
        ZEND_HASH_FOREACH_KEY(Z_ARRVAL_P(value), index, key) {
            if (key || index != expected++) { map = true; break; }
        } ZEND_HASH_FOREACH_END();
    }
    code = map ? pn_data_put_map(data) : pn_data_put_list(data);
    if (code != 0 || !pn_data_enter(data)) return PN_ERR;
    ZEND_HASH_FOREACH_KEY_VAL(Z_ARRVAL_P(value), index, key, child) {
        if (map) {
            if (!key || *budget == 0 || !art_utf8_validate(ZSTR_VAL(key), ZSTR_LEN(key))) return PN_ARG_ERR;
            (*budget)--;
            code = pn_data_put_string(data, pn_bytes(ZSTR_LEN(key), ZSTR_VAL(key)));
            if (code != 0) return code;
        }
        code = art_put_node(data, child, depth + 1, budget, false);
        if (code != 0) return code;
    } ZEND_HASH_FOREACH_END();
    return pn_data_exit(data) ? 0 : PN_ERR;
}

bool art_get_node(pn_data_t *data, zval *value, unsigned depth, size_t *budget)
{
    pn_type_t type = pn_data_type(data);
    if (depth > 16 || *budget == 0) return false;
    (*budget)--;
    if (type != PN_LIST && type != PN_MAP) return art_get_scalar(data, value);
    array_init(value);
    if (!pn_data_enter(data)) return false;
    while (pn_data_next(data)) {
        zval child;
        zend_string *key = NULL;
        ZVAL_UNDEF(&child);
        if (type == PN_MAP) {
            pn_bytes_t bytes;
            if (*budget == 0 || (pn_data_type(data) != PN_STRING && pn_data_type(data) != PN_SYMBOL)) return false;
            (*budget)--;
            bytes = pn_data_type(data) == PN_STRING ? pn_data_get_string(data) : pn_data_get_symbol(data);
            key = zend_string_init(bytes.start ? bytes.start : "", bytes.size, 0);
            if (!pn_data_next(data)) { zend_string_release(key); return false; }
        }
        if (!art_get_node(data, &child, depth + 1, budget)) {
            if (key) zend_string_release(key);
            if (!Z_ISUNDEF(child)) zval_ptr_dtor(&child);
            return false;
        }
        if (key) { zend_hash_update(Z_ARRVAL_P(value), key, &child); zend_string_release(key); }
        else add_next_index_zval(value, &child);
    }
    return pn_data_exit(data);
}


/** Создаёт ulong, uuid, binary или string без потери типа из строкового value. */
PHP_METHOD(Artemis_AmqpValue, __construct)
{
    zend_string *type = NULL, *value = NULL;
    pn_atom_t atom;
    zval normalized, rv;
    zval *field;
    ZEND_PARSE_PARAMETERS_START(2, 2)
        Z_PARAM_STR(type)
        Z_PARAM_STR(value)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_atom_parse(type, value, &atom)) { art_throw("Недопустимый тип или значение AmqpValue"); return; }
    if (!art_atom_to_value(atom, &normalized)) return;
    field = art_read(art_value_ce, &normalized, "type", &rv); art_write(art_value_ce, ZEND_THIS, "type", field);
    field = art_read(art_value_ce, &normalized, "value", &rv); art_write(art_value_ce, ZEND_THIS, "value", field);
    zval_ptr_dtor(&normalized);
}

/** Возвращает название типа AMQP. */
PHP_METHOD(Artemis_AmqpValue, getType)
{
    zval rv, *field;
    ZEND_PARSE_PARAMETERS_NONE();
    field = art_read(art_value_ce, ZEND_THIS, "type", &rv);
    if (Z_TYPE_P(field) != IS_STRING) { art_throw("AmqpValue не инициализирован"); return; }
    RETURN_ZVAL(field, 1, 0);
}
/** Возвращает каноническое строковое значение либо точные байты binary. */
PHP_METHOD(Artemis_AmqpValue, getValue)
{
    zval rv, *field;
    ZEND_PARSE_PARAMETERS_NONE();
    field = art_read(art_value_ce, ZEND_THIS, "value", &rv);
    if (Z_TYPE_P(field) != IS_STRING) { art_throw("AmqpValue не инициализирован"); return; }
    RETURN_ZVAL(field, 1, 0);
}

void art_set_identifier(INTERNAL_FUNCTION_PARAMETERS, bool correlation)
{
    zval *value = NULL;
    pn_atom_t atom;
    int code;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(value, art_value_ce)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (!art_atom_from_value(value, &atom)) return;
    code = correlation ? pn_message_set_correlation_id(ART_OBJ(ZEND_THIS)->as.message, atom) : pn_message_set_id(ART_OBJ(ZEND_THIS)->as.message, atom);
    if (code != 0) { art_throw("Ошибка установки идентификатора"); return; }
    if (!art_message_patch(ART_OBJ(ZEND_THIS), 0x73, correlation ? 5 : 0)) { art_throw("Не удалось обновить идентификатор"); return; }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}
void art_get_identifier(INTERNAL_FUNCTION_PARAMETERS, bool correlation)
{
    pn_atom_t atom;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    atom = correlation ? pn_message_get_correlation_id(ART_OBJ(ZEND_THIS)->as.message) : pn_message_get_id(ART_OBJ(ZEND_THIS)->as.message);
    if (atom.type == PN_NULL) RETURN_NULL();
    (void) art_atom_to_value(atom, return_value);
}
/** Устанавливает типизированный message-id без потери точности. */
PHP_METHOD(Artemis_Message, setMessageIdValue) { art_set_identifier(INTERNAL_FUNCTION_PARAM_PASSTHRU, false); }
/** Возвращает типизированный message-id либо null. */
PHP_METHOD(Artemis_Message, getMessageIdValue) { art_get_identifier(INTERNAL_FUNCTION_PARAM_PASSTHRU, false); }
/** Устанавливает типизированный correlation-id. */
PHP_METHOD(Artemis_Message, setCorrelationIdValue) { art_set_identifier(INTERNAL_FUNCTION_PARAM_PASSTHRU, true); }
/** Возвращает типизированный correlation-id либо null. */
PHP_METHOD(Artemis_Message, getCorrelationIdValue) { art_get_identifier(INTERNAL_FUNCTION_PARAM_PASSTHRU, true); }
/** Устанавливает стандартное свойство address. */
PHP_METHOD(Artemis_Message, setAddress) { art_set_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 4); }
/** Возвращает address либо null. */
PHP_METHOD(Artemis_Message, getAddress) { art_get_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 4); }
/** Устанавливает стандартное свойство reply-to. */
PHP_METHOD(Artemis_Message, setReplyTo) { art_set_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 5); }
/** Возвращает reply-to либо null. */
PHP_METHOD(Artemis_Message, getReplyTo) { art_get_field(INTERNAL_FUNCTION_PARAM_PASSTHRU, 5); }

/** Устанавливает скалярное, map или list тело с ограничением глубины и сложности. */
PHP_METHOD(Artemis_Message, setBodyValue)
{
    zval *value = NULL;
    pn_data_t *temporary;
    size_t budget = 4096;
    int code;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ZVAL(value)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (!art_message_legacy_size(value)) return;
    temporary = pn_data(0);
    if (!temporary) { art_throw("Не удалось выделить дерево сообщения"); return; }
    code = art_put_node(temporary, value, 0, &budget, false);
    if (code == 0) code = pn_data_copy(pn_message_body(ART_OBJ(ZEND_THIS)->as.message), temporary);
    pn_data_free(temporary);
    if (code != 0) { if (!EG(exception)) art_throw("Неподдерживаемое тело или превышены глубина/число значений"); return; }
    (void) pn_message_set_inferred(ART_OBJ(ZEND_THIS)->as.message, false);
    if (!art_message_patch(ART_OBJ(ZEND_THIS), 0x75, -1)) { art_throw("Не удалось обновить тело"); return; }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}
/** Возвращает скалярное или структурированное тело без преобразования больших чисел во float. */
PHP_METHOD(Artemis_Message, getBodyValue)
{
    pn_data_t *body;
    size_t budget = 4096;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_single_body(ART_OBJ(ZEND_THIS)) || !art_message_native(ART_OBJ(ZEND_THIS))) return;
    body = pn_message_body(ART_OBJ(ZEND_THIS)->as.message);
    pn_data_rewind(body);
    if (!pn_data_next(body)) RETURN_NULL();
    if (!art_get_node(body, return_value, 0, &budget) || pn_data_next(body)) {
        if (!EG(exception)) art_throw("Неподдерживаемая структура тела");
    }
}

bool art_encode(pn_message_t *message, size_t limit, char **buffer, size_t *capacity, size_t *length)
{
    int code;
    if (*capacity == 0) {
        *capacity = limit < 1024 ? limit : 1024;
        *buffer = emalloc(*capacity);
    }
    for (;;) {
        *length = *capacity;
        code = pn_message_encode(message, *buffer, length);
        if (code != PN_OVERFLOW) break;
        if (*capacity >= limit) { art_throw("Закодированное сообщение превышает установленный лимит"); return false; }
        *capacity = *capacity > limit / 2 ? limit : *capacity * 2;
        *buffer = erealloc(*buffer, *capacity);
    }
    if (code != 0 || !art_wire_validate(*buffer, *length, 4096, 16)) {
        art_throw("Ошибка кодирования или превышен лимит сложности AMQP"); return false;
    }
    return true;
}


/** Возвращает полное кодированное AMQP-сообщение. */
PHP_METHOD(Artemis_Message, toEncoded)
{
    zend_string *bytes;
    ZEND_PARSE_PARAMETERS_NONE();
    bytes=art_message_current(ART_OBJ(ZEND_THIS));if(bytes)RETURN_STR_COPY(bytes);
}
/** Декодирует сообщение после проверки границ, глубины и числа значений. */
PHP_METHOD(Artemis_Message, fromEncoded)
{
    zend_string *encoded = NULL;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_STR(encoded)
    ZEND_PARSE_PARAMETERS_END();
    object_init_ex(return_value, art_message_ce);
    if (!art_message_import(ART_OBJ(return_value), ZSTR_VAL(encoded), ZSTR_LEN(encoded), false)) art_throw("Некорректное или слишком сложное AMQP-сообщение");
}
/** Возвращает число предыдущих попыток доставки, переданное брокером. */
PHP_METHOD(Artemis_Message, getDeliveryCount)
{
    uint32_t count;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    count = pn_message_get_delivery_count(ART_OBJ(ZEND_THIS)->as.message);
#if SIZEOF_ZEND_LONG == 4
    if (count > (uint32_t) ZEND_LONG_MAX) { art_throw("delivery-count вне диапазона PHP int"); return; }
#endif
    RETURN_LONG((zend_long) count);
}
/** Возвращает признак повторной доставки по заголовку delivery-count. */
PHP_METHOD(Artemis_Message, isRedelivered)
{
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    RETURN_BOOL(pn_message_get_delivery_count(ART_OBJ(ZEND_THIS)->as.message) > 0);
}

/** Заменяет message-annotations картой символических имён и скалярных/структурных значений. */
PHP_METHOD(Artemis_Message, setAnnotations)
{
    zval *values = NULL, *value = NULL;
    zend_string *key;
    pn_data_t *data;
    size_t budget = 4096;
    int code;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ARRAY(values)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    if (!art_message_legacy_size(values)) return;
    data = pn_data(0);
    if (!data) { art_throw("Не удалось выделить annotations"); return; }
    code = pn_data_put_map(data);
    if (code == 0 && !pn_data_enter(data)) code = PN_ERR;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(values), key, value) {
        size_t i;
        if (code != 0) break;
        if (!key || budget == 0) { code = PN_ARG_ERR; break; }
        budget--;
        for (i = 0; i < ZSTR_LEN(key); i++) if ((unsigned char) ZSTR_VAL(key)[i] > 127) { code = PN_ARG_ERR; break; }
        if (code != 0) break;
        code = pn_data_put_symbol(data, pn_bytes(ZSTR_LEN(key), ZSTR_VAL(key)));
        if (code == 0) code = art_put_node(data, value, 0, &budget, false);
    } ZEND_HASH_FOREACH_END();
    if (code == 0 && !pn_data_exit(data)) code = PN_ERR;
    if (code == 0) code = pn_data_copy(pn_message_annotations(ART_OBJ(ZEND_THIS)->as.message), data);
    pn_data_free(data);
    if (code != 0) { if (!EG(exception)) art_throw("Некорректные или слишком сложные annotations"); return; }
    if (!art_message_patch(ART_OBJ(ZEND_THIS), 0x72, -1)) { art_throw("Не удалось обновить annotations"); return; }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}
/** Возвращает message-annotations с символическими ключами. */
PHP_METHOD(Artemis_Message, getAnnotations)
{
    pn_data_t *data;
    size_t budget = 4096;
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_message_native(ART_OBJ(ZEND_THIS))) return;
    data=pn_message_annotations(ART_OBJ(ZEND_THIS)->as.message);
    pn_data_rewind(data);
    if (!pn_data_next(data)) { array_init(return_value); return; }
    if (!art_get_node(data, return_value, 0, &budget) && !EG(exception)) art_throw("Неподдерживаемые annotations");
}
