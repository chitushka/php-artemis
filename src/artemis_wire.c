#include "artemis_wire.h"
#include <stdint.h>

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
