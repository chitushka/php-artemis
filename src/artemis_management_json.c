#include "artemis_core.h"
#include "Zend/zend_smart_str.h"
#include "artemis_management.h"

typedef struct { const unsigned char *p; size_t length, offset, nodes, limit; } art_json_cursor;
static void art_json_space(art_json_cursor *c)
{
    while (c->offset < c->length && (c->p[c->offset] == ' ' || c->p[c->offset] == '\r' || c->p[c->offset] == '\n' || c->p[c->offset] == '\t')) c->offset++;
}
static bool art_json_hex(art_json_cursor *c, uint32_t *value)
{
    unsigned i; *value = 0;
    for (i = 0; i < 4; i++) {
        int digit;
        if (c->offset == c->length || (digit = art_hex(c->p[c->offset++])) < 0) return false;
        *value = (*value << 4) | (unsigned) digit;
    }
    return true;
}
static bool art_json_string(art_json_cursor *c, zend_string **output)
{
    smart_str s = {0};
    if (c->offset == c->length || c->p[c->offset++] != '"') return false;
    while (c->offset < c->length) {
        unsigned ch = c->p[c->offset++];
        if (ch == '"') {
            smart_str_0(&s);
            if (!s.s) s.s = zend_string_init("", 0, 0);
            if (!art_utf8_validate(ZSTR_VAL(s.s), ZSTR_LEN(s.s))) goto invalid;
            *output = s.s; return true;
        }
        if (ch < 32) goto invalid;
        if (ch == '\\') {
            if (c->offset == c->length) goto invalid;
            ch = c->p[c->offset++];
            if (ch == 'u') {
                uint32_t cp, low;
                if (!art_json_hex(c, &cp)) goto invalid;
                if (cp >= 0xd800 && cp <= 0xdbff) {
                    if (c->length - c->offset < 2 || c->p[c->offset++] != '\\' || c->p[c->offset++] != 'u' || !art_json_hex(c, &low) || low < 0xdc00 || low > 0xdfff) goto invalid;
                    cp = 0x10000 + ((cp - 0xd800) << 10) + low - 0xdc00;
                } else if (cp >= 0xdc00 && cp <= 0xdfff) goto invalid;
                if (cp < 0x80) smart_str_appendc(&s, (char) cp);
                else if (cp < 0x800) { smart_str_appendc(&s, (char) (0xc0 | (cp >> 6))); smart_str_appendc(&s, (char) (0x80 | (cp & 63))); }
                else {
                    if (cp >= 0x10000) { smart_str_appendc(&s, (char) (0xf0 | (cp >> 18))); smart_str_appendc(&s, (char) (0x80 | ((cp >> 12) & 63))); }
                    else smart_str_appendc(&s, (char) (0xe0 | (cp >> 12)));
                    smart_str_appendc(&s, (char) (0x80 | ((cp >> 6) & 63))); smart_str_appendc(&s, (char) (0x80 | (cp & 63)));
                }
                continue;
            }
            if (ch == 'b') ch = '\b'; else if (ch == 'f') ch = '\f'; else if (ch == 'n') ch = '\n';
            else if (ch == 'r') ch = '\r'; else if (ch == 't') ch = '\t';
            else if (ch != '"' && ch != '\\' && ch != '/') goto invalid;
        }
        smart_str_appendc(&s, (char) ch);
    }
invalid:
    smart_str_free(&s); return false;
}

static bool art_json_node(art_json_cursor *c, zval *output, unsigned depth)
{
    unsigned ch; zval value;
    array_init(output); ZVAL_NULL(&value); art_json_space(c);
    if (depth > 32 || c->nodes++ >= c->limit || c->offset == c->length) return false;
    ch = c->p[c->offset];
    if (ch == '{' || ch == '[') {
        bool object = ch == '{'; unsigned end = object ? '}' : ']';
        HashTable keys;
        zend_hash_init(&keys, 8, NULL, NULL, 0);
        add_assoc_string(output, "type", object ? "object" : "array"); array_init(&value); c->offset++; art_json_space(c);
        if (c->offset < c->length && c->p[c->offset] == end) { c->offset++; goto collection_done; }
        for (;;) {
            zend_string *key = NULL;
            zval child;
            if (object) {
                zval flag;
                if (!art_json_string(c, &key)) goto collection_invalid;
                if (zend_hash_exists(&keys, key)) { zend_string_release(key); goto collection_invalid; }
                ZVAL_TRUE(&flag); zend_hash_add(&keys, key, &flag);
                art_json_space(c);
                if (c->offset == c->length || c->p[c->offset++] != ':') { zend_string_release(key); goto collection_invalid; }
            }
            if (!art_json_node(c, &child, depth + 1)) { if (key) zend_string_release(key); zval_ptr_dtor(&child); goto collection_invalid; }
            if (object) {
                zval pair; array_init(&pair); add_next_index_str(&pair, key); add_next_index_zval(&pair, &child); add_next_index_zval(&value, &pair);
            } else add_next_index_zval(&value, &child);
            art_json_space(c);
            if (c->offset == c->length) goto collection_invalid;
            ch = c->p[c->offset++];
            if (ch == end) break;
            if (ch != ',') goto collection_invalid;
            art_json_space(c);
        }
collection_done:
        zend_hash_destroy(&keys); add_assoc_zval(output, "value", &value); return true;
collection_invalid:
        zend_hash_destroy(&keys); zval_ptr_dtor(&value); return false;
    }
    if (ch == '"') {
        zend_string *text = NULL;
        if (!art_json_string(c, &text)) return false;
        add_assoc_string(output, "type", "string"); add_assoc_str(output, "value", text); return true;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        size_t start = c->offset; bool integer = true;
        if (ch == '-') c->offset++;
        if (c->offset == c->length) return false;
        if (c->p[c->offset] == '0') c->offset++;
        else {
            if (c->p[c->offset] < '1' || c->p[c->offset] > '9') return false;
            while (c->offset < c->length && c->p[c->offset] >= '0' && c->p[c->offset] <= '9') c->offset++;
        }
        if (c->offset < c->length && c->p[c->offset] == '.') {
            integer = false; c->offset++;
            if (c->offset == c->length || c->p[c->offset] < '0' || c->p[c->offset] > '9') return false;
            while (c->offset < c->length && c->p[c->offset] >= '0' && c->p[c->offset] <= '9') c->offset++;
        }
        if (c->offset < c->length && (c->p[c->offset] == 'e' || c->p[c->offset] == 'E')) {
            integer = false; c->offset++;
            if (c->offset < c->length && (c->p[c->offset] == '+' || c->p[c->offset] == '-')) c->offset++;
            if (c->offset == c->length || c->p[c->offset] < '0' || c->p[c->offset] > '9') return false;
            while (c->offset < c->length && c->p[c->offset] >= '0' && c->p[c->offset] <= '9') c->offset++;
        }
        add_assoc_string(output, "type", integer ? "integer" : "number");
        add_assoc_stringl(output, "value", (const char *) c->p + start, c->offset - start); return true;
    }
    if (c->length - c->offset >= 4 && memcmp(c->p + c->offset, "null", 4) == 0) {
        c->offset += 4; add_assoc_string(output, "type", "null"); add_assoc_null(output, "value"); return true;
    }
    if ((c->length - c->offset >= 4 && memcmp(c->p + c->offset, "true", 4) == 0) ||
        (c->length - c->offset >= 5 && memcmp(c->p + c->offset, "false", 5) == 0)) {
        bool truth = ch == 't'; c->offset += truth ? 4 : 5;
        add_assoc_string(output, "type", "bool"); add_assoc_bool(output, "value", truth); return true;
    }
    return false;
}

bool art_management_json(const char *bytes, size_t length, zval *output, size_t *budget)
{
    art_json_cursor cursor = {(const unsigned char *) bytes, length, 0, 0, *budget};
    bool valid = art_json_node(&cursor, output, 0);
    *budget = cursor.nodes >= *budget ? 0 : *budget - cursor.nodes;
    art_json_space(&cursor); return valid && cursor.offset == cursor.length;
}
zval *art_management_value(zval *node)
{
    return node && Z_TYPE_P(node) == IS_ARRAY ? zend_hash_str_find(Z_ARRVAL_P(node), "value", 5) : NULL;
}
const char *art_management_text(zval *node)
{
    zval *value = art_management_value(node);
    return value && Z_TYPE_P(value) == IS_STRING ? Z_STRVAL_P(value) : NULL;
}
zval *art_management_member(zval *node, const char *name)
{
    zval *pairs = art_management_value(node), *pair, *type;
    if (!node || Z_TYPE_P(node) != IS_ARRAY || !(type = zend_hash_str_find(Z_ARRVAL_P(node), "type", 4)) ||
        Z_TYPE_P(type) != IS_STRING || !zend_string_equals_literal(Z_STR_P(type), "object") || !pairs || Z_TYPE_P(pairs) != IS_ARRAY) return NULL;
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(pairs), pair) {
        zval *key = zend_hash_index_find(Z_ARRVAL_P(pair), 0);
        if (Z_STRLEN_P(key) == strlen(name) && memcmp(Z_STRVAL_P(key), name, Z_STRLEN_P(key)) == 0) return zend_hash_index_find(Z_ARRVAL_P(pair), 1);
    } ZEND_HASH_FOREACH_END();
    return NULL;
}
void art_management_quote(smart_str *buffer, const char *bytes, size_t length)
{
    size_t i; const char *hex = "0123456789abcdef";
    smart_str_appendc(buffer, '"');
    for (i = 0; i < length; i++) {
        unsigned ch = (unsigned char) bytes[i];
        if (ch == '"' || ch == '\\') { smart_str_appendc(buffer, '\\'); smart_str_appendc(buffer, (char) ch); }
        else if (ch < 32) { smart_str_appends(buffer, "\\u00"); smart_str_appendc(buffer, hex[ch >> 4]); smart_str_appendc(buffer, hex[ch & 15]); }
        else smart_str_appendc(buffer, (char) ch);
    }
    smart_str_appendc(buffer, '"');
}
