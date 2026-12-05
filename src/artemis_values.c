#include "artemis_core.h"

bool art_options_copy(zval *input, zval *output)
{
    zend_string *key;
    zval *value;
    array_init(output);
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(input), key, value) {
        bool valid = false;
        zval copy;
        ZVAL_DEREF(value);
        if (!key) { art_throw("Настройки должны иметь строковые имена"); return false; }
        if (zend_string_equals_literal(key, "tls") || zend_string_equals_literal(key, "allowInsecureAuth") || zend_string_equals_literal(key, "capturePeer")) {
            valid = Z_TYPE_P(value) == IS_TRUE || Z_TYPE_P(value) == IS_FALSE;
        } else if (zend_string_equals_literal(key, "caFile") || zend_string_equals_literal(key, "certFile") ||
            zend_string_equals_literal(key, "keyFile") || zend_string_equals_literal(key, "keyPassword") ||
            zend_string_equals_literal(key, "peerName") || zend_string_equals_literal(key, "amqpHostname")) {
            valid = Z_TYPE_P(value) == IS_STRING && memchr(Z_STRVAL_P(value), '\0', Z_STRLEN_P(value)) == NULL;
        } else if (zend_string_equals_literal(key, "webSocketPath")) {
            size_t i;
            valid = Z_TYPE_P(value) == IS_STRING && Z_STRLEN_P(value) > 0 && Z_STRLEN_P(value) <= 2048 && Z_STRVAL_P(value)[0] == '/';
            if (valid) for (i = 0; i < Z_STRLEN_P(value); i++) {
                unsigned char byte = (unsigned char) Z_STRVAL_P(value)[i];
                if (byte < 0x21 || byte > 0x7e || byte == '#') { valid = false; break; }
            }
        } else if (zend_string_equals_literal(key, "routingType")) {
            valid = Z_TYPE_P(value) == IS_STRING &&
                (zend_string_equals_literal(Z_STR_P(value), "queue") || zend_string_equals_literal(Z_STR_P(value), "topic") ||
                 zend_string_equals_literal(Z_STR_P(value), "neutral"));
        } else if (zend_string_equals_literal(key, "saslMechanism")) {
            valid = Z_TYPE_P(value) == IS_STRING &&
                (zend_string_equals_literal(Z_STR_P(value), "PLAIN") || zend_string_equals_literal(Z_STR_P(value), "ANONYMOUS") ||
                 zend_string_equals_literal(Z_STR_P(value), "EXTERNAL"));
        } else if (zend_string_equals_literal(key, "idleTimeoutMs")) {
            valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) >= 0 && Z_LVAL_P(value) <= INT_MAX;
        } else if (zend_string_equals_literal(key, "maxMessageBytes")) {
            valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) > 0 && (uint64_t) Z_LVAL_P(value) <= ART_MAX_MESSAGE;
        } else if (zend_string_equals_literal(key, "maxBufferedBytes")) {
            valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) > 0 && Z_LVAL_P(value) <= 67108864;
        } else if (zend_string_equals_literal(key, "maxProperties") ||
            zend_string_equals_literal(key, "maxUnsettled") || zend_string_equals_literal(key, "prefetch")) {
            valid = Z_TYPE_P(value) == IS_LONG && Z_LVAL_P(value) >= 1 && Z_LVAL_P(value) <= 16384;
        }
        if (!valid) { art_throw("Неизвестная настройка или недопустимое значение ConnectionOptions"); return false; }
        ZVAL_COPY(&copy, value);
        zend_hash_update(Z_ARRVAL_P(output), key, &copy);
    } ZEND_HASH_FOREACH_END();
    {
        zval *tls = zend_hash_str_find(Z_ARRVAL_P(output), "tls", sizeof("tls") - 1);
        bool enabled = tls && Z_TYPE_P(tls) == IS_TRUE;
        bool cert = zend_hash_str_exists(Z_ARRVAL_P(output), "certFile", sizeof("certFile") - 1);
        bool key_file = zend_hash_str_exists(Z_ARRVAL_P(output), "keyFile", sizeof("keyFile") - 1);
        if (cert != key_file || (!cert && zend_hash_str_exists(Z_ARRVAL_P(output), "keyPassword", sizeof("keyPassword") - 1)) ||
            (!enabled && (cert || key_file ||
                zend_hash_str_exists(Z_ARRVAL_P(output), "caFile", sizeof("caFile") - 1) ||
                zend_hash_str_exists(Z_ARRVAL_P(output), "peerName", sizeof("peerName") - 1)))) {
            art_throw("Параметры сертификатов требуют tls=true; certFile и keyFile задаются вместе");
            return false;
        }
        {
            zval *mechanism = zend_hash_str_find(Z_ARRVAL_P(output), "saslMechanism", sizeof("saslMechanism") - 1);
            if (mechanism && zend_string_equals_literal(Z_STR_P(mechanism), "EXTERNAL") && (!enabled || !cert)) {
                art_throw("SASL EXTERNAL требует TLS и клиентский сертификат"); return false;
            }
        }
    }
    return true;
}

zval *art_option(art_object *c, const char *name)
{
    return Z_ISUNDEF(c->refs[ART_REF_PAYLOAD]) ? NULL : zend_hash_str_find(Z_ARRVAL(c->refs[ART_REF_PAYLOAD]), name, strlen(name));
}

zend_long art_option_long(art_object *c, const char *name, zend_long fallback)
{
    zval *value = art_option(c, name);
    return value ? Z_LVAL_P(value) : fallback;
}

bool art_option_bool(art_object *c, const char *name)
{
    zval *value = art_option(c, name);
    return value && Z_TYPE_P(value) == IS_TRUE;
}

const char *art_option_string(art_object *c, const char *name)
{
    zval *value = art_option(c, name);
    return value && Z_STRLEN_P(value) ? Z_STRVAL_P(value) : NULL;
}

zval *art_read(zend_class_entry *ce, zval *object, const char *name, zval *rv)
{
#if PHP_VERSION_ID < 80000
    return zend_read_property(ce, object, name, strlen(name), 1, rv);
#else
    return zend_read_property(ce, Z_OBJ_P(object), name, strlen(name), 1, rv);
#endif
}

void art_write(zend_class_entry *ce, zval *object, const char *name, zval *value)
{
#if PHP_VERSION_ID < 80000
    zend_update_property(ce, object, name, strlen(name), value);
#else
    zend_update_property(ce, Z_OBJ_P(object), name, strlen(name), value);
#endif
}

int art_hex(unsigned char byte)
{
    if (byte >= '0' && byte <= '9') return byte - '0';
    if (byte >= 'a' && byte <= 'f') return byte - 'a' + 10;
    if (byte >= 'A' && byte <= 'F') return byte - 'A' + 10;
    return -1;
}

/* Разбор без float и знакового переполнения сохраняет полный диапазон AMQP ulong. */
bool art_atom_parse(zend_string *type, zend_string *value, pn_atom_t *atom)
{
    size_t i;
    memset(atom, 0, sizeof(*atom));
    if (zend_string_equals_literal(type, "ulong")) {
        uint64_t number = 0;
        if (ZSTR_LEN(value) == 0 || ZSTR_LEN(value) > 20) return false;
        for (i = 0; i < ZSTR_LEN(value); i++) {
            unsigned digit = (unsigned char) ZSTR_VAL(value)[i] - (unsigned) '0';
            if (digit > 9 || number > (UINT64_MAX - digit) / 10) return false;
            number = number * 10 + digit;
        }
        atom->type = PN_ULONG; atom->u.as_ulong = number;
    } else if (zend_string_equals_literal(type, "uuid")) {
        size_t offset = 0;
        atom->type = PN_UUID;
        if (ZSTR_LEN(value) != 36) return false;
        for (i = 0; i < 36;) {
            int high, low;
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (ZSTR_VAL(value)[i++] != '-') return false;
                continue;
            }
            high = art_hex((unsigned char) ZSTR_VAL(value)[i++]);
            low = art_hex((unsigned char) ZSTR_VAL(value)[i++]);
            if (high < 0 || low < 0 || offset >= 16) return false;
            atom->u.as_uuid.bytes[offset++] = (unsigned char) ((high << 4) | low);
        }
    } else if (zend_string_equals_literal(type, "binary") || zend_string_equals_literal(type, "string")) {
        atom->type = zend_string_equals_literal(type, "binary") ? PN_BINARY : PN_STRING;
        if (atom->type == PN_STRING && !art_utf8_validate(ZSTR_VAL(value), ZSTR_LEN(value))) return false;
        atom->u.as_bytes = pn_bytes(ZSTR_LEN(value), ZSTR_VAL(value));
    } else return false;
    return true;
}

bool art_atom_from_value(zval *object, pn_atom_t *atom)
{
    zval type_rv, value_rv;
    zval *type = art_read(art_value_ce, object, "type", &type_rv);
    zval *value = art_read(art_value_ce, object, "value", &value_rv);
    if (Z_TYPE_P(type) != IS_STRING || Z_TYPE_P(value) != IS_STRING ||
        !art_atom_parse(Z_STR_P(type), Z_STR_P(value), atom)) {
        art_throw("Некорректное значение AmqpValue"); return false;
    }
    return true;
}

bool art_atom_to_value(pn_atom_t atom, zval *output)
{
    zval type, value;
    const char *name;
    char text[64];
    if (atom.type == PN_ULONG) {
        name = "ulong";
        (void) snprintf(text, sizeof(text), "%llu", (unsigned long long) atom.u.as_ulong);
        ZVAL_STRING(&value, text);
    } else if (atom.type == PN_UUID) {
        size_t i, offset = 0;
        const char *hex = "0123456789abcdef";
        name = "uuid";
        for (i = 0; i < 16; i++) {
            unsigned byte = (unsigned char) atom.u.as_uuid.bytes[i];
            if (i == 4 || i == 6 || i == 8 || i == 10) text[offset++] = '-';
            text[offset++] = hex[byte >> 4]; text[offset++] = hex[byte & 15u];
        }
        text[offset] = '\0'; ZVAL_STRINGL(&value, text, offset);
    } else if (atom.type == PN_BINARY || atom.type == PN_STRING) {
        name = atom.type == PN_BINARY ? "binary" : "string";
        ZVAL_STRINGL(&value, atom.u.as_bytes.start ? atom.u.as_bytes.start : "", atom.u.as_bytes.size);
    } else { art_throw("Неподдерживаемый тип идентификатора AMQP"); return false; }
    object_init_ex(output, art_value_ce);
    ZVAL_STRING(&type, name);
    art_write(art_value_ce, output, "type", &type);
    art_write(art_value_ce, output, "value", &value);
    zval_ptr_dtor(&type); zval_ptr_dtor(&value);
    return true;
}
