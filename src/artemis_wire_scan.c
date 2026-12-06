#include "artemis_wire.h"
#include <stdint.h>
#include <string.h>

typedef struct {
    const unsigned char *p;
    size_t size, pos, left;
    unsigned depth;
} art_scan_cursor;

static const char *const art_section_symbols[] = {
    "amqp:header:list", "amqp:delivery-annotations:map", "amqp:message-annotations:map",
    "amqp:properties:list", "amqp:application-properties:map", "amqp:data:binary",
    "amqp:amqp-sequence:list", "amqp:amqp-value:*", "amqp:footer:map"
};
const char *art_wire_section_name(unsigned id)
{
    static const char *const names[] = {"header", "delivery-annotations", "message-annotations", "properties",
        "application-properties", "data", "amqp-sequence", "amqp-value", "footer"};
    return id >= 0x70 && id <= 0x78 ? names[id - 0x70] : NULL;
}
static bool art_scan_uint(art_scan_cursor *c, unsigned width, uint32_t *value)
{
    unsigned i; *value = 0;
    if (width > c->size - c->pos) return false;
    for (i = 0; i < width; i++) *value = (*value << 8) | c->p[c->pos++];
    return true;
}
static bool art_scan_descriptor(art_scan_cursor *c)
{
    return c->pos < c->size && (c->p[c->pos] == 0x44 || c->p[c->pos] == 0x53 || c->p[c->pos] == 0x80 || c->p[c->pos] == 0xa3 || c->p[c->pos] == 0xb3);
}
static bool art_scan_constructor(uint32_t code)
{
    switch(code){
        case 0x41:case 0x42:case 0x43:case 0x44:case 0x45:case 0x50:case 0x51:case 0x52:case 0x53:case 0x54:case 0x55:case 0x56:
        case 0x60:case 0x61:case 0x70:case 0x71:case 0x72:case 0x73:case 0x74:case 0x80:case 0x81:case 0x82:case 0x83:case 0x84:
        case 0x94:case 0x98:case 0xa0:case 0xa1:case 0xa3:case 0xb0:case 0xb1:case 0xb3:case 0xc0:case 0xc1:case 0xd0:case 0xd1:case 0xe0:case 0xf0:return true;
        default:return false;
    }
}

/* Конструктор array читается один раз, а его значения проверяются с теми же границами и бюджетом. */
static bool art_scan_value(art_scan_cursor *c, unsigned depth, int constructor)
{
    uint32_t code, size, count; unsigned width = 0;
    if (depth > c->depth || !c->left) return false;
    c->left--;
    if (constructor < 0) { if (!art_scan_uint(c, 1, &code)) return false; } else code = (uint32_t) constructor;
    switch (code) {
        case 0x00:
            if (!art_scan_descriptor(c)) return false;
            return art_scan_value(c, depth + 1, -1) && art_scan_value(c, depth + 1, -1);
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: return true;
        case 0x56:
            return art_scan_uint(c, 1, &size) && size <= 1;
        case 0x73:
            return art_scan_uint(c, 4, &size) && size <= 0x10ffff && !(size >= 0xd800 && size <= 0xdfff);
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: width = 1; break;
        case 0x60: case 0x61: width = 2; break;
        case 0x70: case 0x71: case 0x72: case 0x74: width = 4; break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: width = 8; break;
        case 0x94: case 0x98: width = 16; break;
        case 0xa0: case 0xa1: case 0xa3: case 0xb0: case 0xb1: case 0xb3:
            if (!art_scan_uint(c, code < 0xb0 ? 1 : 4, &size)) return false;
            width = size; break;
        case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xe0: case 0xf0: {
            unsigned bytes = code == 0xc0 || code == 0xc1 || code == 0xe0 ? 1 : 4, descriptors = 0;
            size_t outer = c->size, end;
            int element = -1;
            if (!art_scan_uint(c, bytes, &size) || size < bytes || size > c->size - c->pos) return false;
            end = c->pos + size; c->size = end;
            if (!art_scan_uint(c, bytes, &count) || count > c->left || ((code == 0xc1 || code == 0xd1) && count % 2)) return false;
            if (code == 0xe0 || code == 0xf0) {
                if (!art_scan_uint(c, 1, &size)) return false;
                while (size == 0) {
                    if (++descriptors > c->depth || depth + descriptors > c->depth || !art_scan_descriptor(c) ||
                        !art_scan_value(c, depth + descriptors, -1) || !art_scan_uint(c, 1, &size)) return false;
                }
                if (!art_scan_constructor(size)) return false;
                element = (int) size;
            }
            while (count--) if (!art_scan_value(c, depth + 1 + descriptors, element)) return false;
            if (c->pos != end) return false;
            c->size = outer; return true;
        }
        default: return false;
    }
    if (width > c->size - c->pos) return false;
    if ((code == 0xa1 || code == 0xb1) && !art_utf8_validate((const char *) c->p + c->pos, width)) return false;
    if (code == 0xa3 || code == 0xb3) {
        size_t i;
        for (i = 0; i < width; i++) if (c->p[c->pos + i] > 127) return false;
    }
    c->pos += width; return true;
}

bool art_wire_split(const char *bytes, size_t length, size_t nodes, unsigned depth,
    art_wire_section *sections, size_t capacity, size_t *count)
{
    art_scan_cursor c = {(const unsigned char *) bytes, length, 0, nodes, depth};
    unsigned previous = 0, body = 0;
    *count = 0;
    if ((!bytes && length) || !nodes || depth > 64) return false;
    while (c.pos < c.size) {
        art_wire_section section;
        uint32_t code, id = 0, high, type; size_t i;
        section.start = c.pos;
        if (c.left < 2 || !art_scan_uint(&c, 1, &code) || code != 0 || !art_scan_uint(&c, 1, &code)) return false;
        c.left -= 2;
        if (code == 0x53) { if (!art_scan_uint(&c, 1, &id)) return false; }
        else if (code == 0x80) { if (!art_scan_uint(&c, 4, &high) || high || !art_scan_uint(&c, 4, &id)) return false; }
        else if (code == 0xa3 || code == 0xb3) {
            uint32_t size;
            if (!art_scan_uint(&c, code == 0xa3 ? 1 : 4, &size) || size > c.size - c.pos) return false;
            for (i = 0; i < sizeof(art_section_symbols) / sizeof(*art_section_symbols); i++)
                if (strlen(art_section_symbols[i]) == size && memcmp(c.p + c.pos, art_section_symbols[i], size) == 0) { id = 0x70u + (uint32_t) i; break; }
            c.pos += size;
        } else return false;
        if (id < 0x70 || id > 0x78 || id < previous ||
            (id == previous && id != 0x75 && id != 0x76)) return false;
        if (id >= 0x75 && id <= 0x77) {
            if (body && (body != id || id == 0x77)) return false;
            body = id;
        }
        section.id = id; section.value = c.pos;
        if (c.pos == c.size) return false;
        type = c.p[c.pos];
        if ((id == 0x70 || id == 0x73 || id == 0x76) && type != 0x45 && type != 0xc0 && type != 0xd0) return false;
        if ((id == 0x71 || id == 0x72 || id == 0x74 || id == 0x78) && type != 0xc1 && type != 0xd1) return false;
        if (id == 0x75 && type != 0xa0 && type != 0xb0) return false;
        if (!art_scan_value(&c, 0, -1)) return false;
        section.end = c.pos; previous = id;
        if (sections) { if (*count >= capacity) return false; sections[*count] = section; }
        (*count)++;
    }
    return true;
}
bool art_wire_validate(const char *bytes, size_t length, size_t nodes, unsigned depth)
{
    size_t count;
    return art_wire_split(bytes, length, nodes, depth, NULL, 0, &count);
}
