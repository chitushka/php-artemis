#include "artemis_wire.h"
#include <stdint.h>
#include <string.h>

typedef struct {
    const unsigned char *bytes;
    size_t length;
    size_t offset;
    size_t remaining;
    unsigned max_depth;
    unsigned section;
} art_cursor;

static bool art_number(art_cursor *c, unsigned width, uint32_t *value)
{
    unsigned i;
    *value = 0;
    if ((size_t) width > c->length - c->offset) return false;
    for (i = 0; i < width; i++) *value = (*value << 8) | c->bytes[c->offset++];
    return true;
}

/* Стандартные текстовые поля Proton доступны через C-строки и не допускают NUL. */
static bool art_cstring_field(const art_cursor *cursor)
{
    art_cursor probe = *cursor;
    uint32_t code, size;
    if (!art_number(&probe, 1, &code)) return false;
    if (code == 0x40) return true;
    if (code != 0xa1 && code != 0xb1 && code != 0xa3 && code != 0xb3) return false;
    if (!art_number(&probe, code < 0xb0 ? 1 : 4, &size) || size > probe.length - probe.offset) return false;
    return memchr(probe.bytes + probe.offset, 0, size) == NULL;
}

/* Проверка секций до Proton исключает потерю данных при объединении или замене тела. */
static bool art_section_id(const art_cursor *cursor, unsigned *section)
{
    static const char *const symbols[] = {
        "amqp:header:list", "amqp:delivery-annotations:map", "amqp:message-annotations:map",
        "amqp:properties:list", "amqp:application-properties:map", "amqp:data:binary",
        "amqp:amqp-sequence:list", "amqp:amqp-value:*", "amqp:footer:map"
    };
    art_cursor probe = *cursor;
    uint32_t code, value = 0, high, type;
    unsigned i;
    if (!art_number(&probe, 1, &code) || code != 0 || !art_number(&probe, 1, &code)) return false;
    if (code == 0x53) {
        if (!art_number(&probe, 1, &value)) return false;
    } else if (code == 0x80) {
        if (!art_number(&probe, 4, &high) || high != 0 || !art_number(&probe, 4, &value)) return false;
    } else if (code == 0xa3 || code == 0xb3) {
        uint32_t length;
        if (!art_number(&probe, code == 0xa3 ? 1 : 4, &length) || length > probe.length - probe.offset) return false;
        for (i = 0; i < sizeof(symbols) / sizeof(symbols[0]); i++) {
            if (strlen(symbols[i]) == length && memcmp(probe.bytes + probe.offset, symbols[i], length) == 0) {
                value = 0x70u + i; break;
            }
        }
        probe.offset += length;
    } else return false;
    if (value < 0x70 || value > 0x78 || !art_number(&probe, 1, &type)) return false;
    if ((value == 0x70 || value == 0x73 || value == 0x76) && type != 0x45 && type != 0xc0 && type != 0xd0) return false;
    if ((value == 0x71 || value == 0x72 || value == 0x74 || value == 0x78) && type != 0xc1 && type != 0xd1) return false;
    if (value == 0x75 && type != 0xa0 && type != 0xb0) return false;
    *section = (unsigned) value;
    return true;
}

static bool art_scan(art_cursor *c, unsigned depth)
{
    uint32_t code, size, count;
    size_t width = 0;
    if (depth > c->max_depth || c->remaining == 0 || !art_number(c, 1, &code)) return false;
    c->remaining--;
    if (code == 0x00) return art_scan(c, depth + 1) && art_scan(c, depth + 1);
    switch (code) {
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: return true;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: width = 1; break;
        case 0x60: case 0x61: width = 2; break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: width = 4; break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: width = 8; break;
        case 0x94: case 0x98: width = 16; break;
        case 0xa0: case 0xa1: case 0xa3:
        case 0xb0: case 0xb1: case 0xb3:
            if (!art_number(c, code < 0xb0 ? 1 : 4, &size)) return false;
            width = size;
            break;
        case 0xc0: case 0xc1: case 0xd0: case 0xd1: {
            size_t outer = c->length, end;
            uint32_t index = 0;
            unsigned field_width = code < 0xd0 ? 1 : 4;
            if (!art_number(c, field_width, &size) || size < field_width || size > c->length - c->offset) return false;
            end = c->offset + size;
            c->length = end;
            if (!art_number(c, field_width, &count) || count > c->remaining || ((code & 1u) && (count & 1u))) return false;
            while (count-- > 0) {
                if (c->section == 0x73 && depth == 1 &&
                    (index == 2 || index == 3 || index == 4 || index == 6 || index == 7 || index == 10 || index == 12) &&
                    !art_cstring_field(c)) return false;
                if (!art_scan(c, depth + 1)) return false;
                index++;
            }
            if (c->offset != end) return false;
            c->length = outer;
            return true;
        }
        default: return false;
    }
    if (width > c->length - c->offset) return false;
    if ((code == 0xa1 || code == 0xb1) && !art_utf8_validate((const char *) c->bytes + c->offset, width)) return false;
    if (code == 0xa3 || code == 0xb3) {
        size_t i;
        for (i = 0; i < width; i++) if (c->bytes[c->offset + i] > 127) return false;
    }
    c->offset += width;
    return true;
}

bool art_wire_validate(const char *bytes, size_t length, size_t nodes, unsigned depth)
{
    art_cursor cursor;
    unsigned previous = 0;
    bool body = false;
    if (!bytes || length == 0 || nodes == 0 || depth > 64) return false;
    cursor.bytes = (const unsigned char *) bytes;
    cursor.length = length;
    cursor.offset = 0;
    cursor.remaining = nodes;
    cursor.max_depth = depth;
    cursor.section = 0;
    while (cursor.offset < length) {
        unsigned section;
        if (!art_section_id(&cursor, &section) || section <= previous) return false;
        if (section >= 0x75 && section <= 0x77) {
            if (body) return false;
            body = true;
        }
        previous = section;
        cursor.section = section;
        if (!art_scan(&cursor, 0)) return false;
    }
    return true;
}

bool art_utf8_validate(const char *bytes, size_t length)
{
    size_t i = 0;
    if (!bytes) return length == 0;
    while (i < length) {
        uint32_t cp, minimum;
        unsigned need, lead = (unsigned char) bytes[i++];
        if (lead < 0x80) continue;
        if (lead >= 0xc2 && lead <= 0xdf) { need = 1; cp = lead & 0x1fu; minimum = 0x80; }
        else if (lead >= 0xe0 && lead <= 0xef) { need = 2; cp = lead & 0x0fu; minimum = 0x800; }
        else if (lead >= 0xf0 && lead <= 0xf4) { need = 3; cp = lead & 0x07u; minimum = 0x10000; }
        else return false;
        if ((size_t) need > length - i) return false;
        while (need-- > 0) {
            unsigned next = (unsigned char) bytes[i++];
            if ((next & 0xc0u) != 0x80u) return false;
            cp = (cp << 6) | (next & 0x3fu);
        }
        if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
    }
    return true;
}
