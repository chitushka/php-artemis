#include "artemis_core.h"
#include <proton/logger.h>
#include <stdlib.h>

#define ART_META_FRAME 65536u
#define ART_META_TOTAL (8u * 1024u * 1024u)
#define ART_META_RECORDS 1024u

typedef struct { char *bytes; size_t length; uint64_t revision, observed; unsigned channel; } art_remote_frame;
typedef struct art_remote_transfer art_remote_transfer;
struct art_remote_transfer {
    art_remote_transfer *next;
    art_remote_record *owner;
    art_remote_frame frame;
    unsigned char tag[256];size_t tag_size;
};
struct art_remote_record {
    art_remote_record *next;
    pn_session_t *session;
    char *name;
    unsigned local_channel, remote_channel, remote_handle;
    art_remote_frame opened, flow, closed;
};
/* Callback Proton не обращается к Zend: этот контекст переносится вместе с persistent-транспортом. */
struct art_observer {
    art_remote_record root, *records;
    art_remote_transfer *transfers;
    size_t transfer_count;
    unsigned char frame[ART_META_FRAME];
    size_t expected, used, total, count;
    bool incoming, limited;
    uint64_t revision;
};

typedef struct { const unsigned char *p; size_t n, pos, nodes; } art_meta_cursor;
static bool art_meta_uint(art_meta_cursor *c, unsigned width, uint32_t *value)
{
    unsigned i; *value = 0;
    if (width > c->n - c->pos) return false;
    for (i = 0; i < width; i++) *value = (*value << 8) | c->p[c->pos++];
    return true;
}
/* Ограничения проверяются до построения дерева Proton, включая общий конструктор AMQP array. */
static bool art_meta_scan(art_meta_cursor *c, unsigned depth, int constructor)
{
    uint32_t code, size, count; size_t end; unsigned width = 0;
    if (depth > 24 || c->nodes++ >= 4096) return false;
    if (constructor < 0) { if (!art_meta_uint(c, 1, &code)) return false; } else code = (uint32_t) constructor;
    switch (code) {
        case 0x00: return art_meta_scan(c, depth + 1, -1) && art_meta_scan(c, depth + 1, -1);
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: break;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: width = 1; break;
        case 0x60: case 0x61: width = 2; break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: width = 4; break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: width = 8; break;
        case 0x94: case 0x98: width = 16; break;
        case 0xa0: case 0xa1: case 0xa3: case 0xb0: case 0xb1: case 0xb3:
            if (!art_meta_uint(c, code < 0xb0 ? 1 : 4, &size) || size > c->n - c->pos) return false;
            c->pos += size; return true;
        case 0xc0: case 0xc1: case 0xd0: case 0xd1: case 0xe0: case 0xf0: {
            unsigned bytes = code < 0xd0 || code == 0xe0 ? 1 : 4;
            int element = -1;
            if (!art_meta_uint(c, bytes, &size) || size > c->n - c->pos || size < bytes) return false;
            end = c->pos + size;
            if (!art_meta_uint(c, bytes, &count) || count > 4096 || ((code == 0xc1 || code == 0xd1) && count % 2)) return false;
            if (code == 0xe0 || code == 0xf0) {
                if (!art_meta_uint(c, 1, &size)) return false;
                if (size == 0) {
                    if (!art_meta_scan(c, depth + 1, -1) || !art_meta_uint(c, 1, &size)) return false;
                }
                if (size == 0x00 || size == 0x40) return false;
                element = (int) size;
            }
            while (count--) if (!art_meta_scan(c, depth + 1, element) || c->pos > end) return false;
            return c->pos == end;
        }
        default: return false;
    }
    if (width > c->n - c->pos) return false;
    c->pos += width; return true;
}

static pn_data_t *art_remote_decode(const char *bytes, size_t length, uint64_t *descriptor)
{
    art_meta_cursor cursor = {(const unsigned char *) bytes, length, 0, 0};
    pn_data_t *data;
    if (!art_meta_scan(&cursor, 0, -1) || cursor.pos != length) return NULL;
    data = pn_data(0);
    if (!data) return NULL;
    if (pn_data_decode(data, bytes, length) != (ssize_t) length) goto invalid;
    pn_data_rewind(data);
    if (!pn_data_next(data) || pn_data_type(data) != PN_DESCRIBED || !pn_data_enter(data) ||
        !pn_data_next(data) || pn_data_type(data) != PN_ULONG) goto invalid;
    *descriptor = pn_data_get_ulong(data);
    if (!pn_data_next(data) || pn_data_type(data) != PN_LIST || !pn_data_enter(data)) goto invalid;
    return data;
invalid:
    pn_data_free(data); return NULL;
}

static void art_remote_frame_free(art_observer *o, art_remote_frame *frame)
{
    if (frame->bytes) { o->total -= frame->length; free(frame->bytes); }
    memset(frame, 0, sizeof(*frame));
}
static void art_remote_store(art_observer *o, art_remote_frame *frame, const char *bytes, size_t length)
{
    char *copy;
    art_remote_frame_free(o, frame);
    if (length > ART_META_TOTAL - o->total || !(copy = malloc(length))) { o->limited = true; return; }
    memcpy(copy, bytes, length); frame->bytes = copy; frame->length = length;
    frame->revision = ++o->revision; o->total += length;
    frame->observed = (uint64_t) pn_proactor_now_64(); frame->channel = ((unsigned) o->frame[6] << 8) | o->frame[7];
}

static void art_remote_frame_ready(art_observer *o)
{
    unsigned channel = ((unsigned) o->frame[6] << 8) | o->frame[7];
    size_t offset = (size_t) o->frame[4] * 4;
    uint64_t code;
    pn_data_t *data;
    art_remote_record *r = NULL, *session = NULL, *it;
    if (offset > o->used || offset < 8 || o->frame[5] != 0 || o->used == offset) return;
    /* TRANSFER и SASL не входят в метаданные; сообщения не декодируются и не сохраняются. */
    if (o->used >= offset + 3 && o->frame[offset] == 0 && o->frame[offset + 1] == 0x53 && o->frame[offset + 2] == 0x14) return;
    data = art_remote_decode((const char *) o->frame + offset, o->used - offset, &code);
    if (!data) return;
    for (it = o->records; it; it = it->next) if (!it->name && it->remote_channel == channel) { session = it; break; }
    if (code == 0x10 || code == 0x18) r = &o->root;
    else if (code == 0x11) {
        if (o->incoming && pn_data_next(data) && pn_data_type(data) == PN_USHORT) {
            unsigned local = pn_data_get_ushort(data);
            for (it = o->records; it; it = it->next) if (!it->name && it->local_channel == local) { r = it; r->remote_channel = channel; break; }
        } else if (!o->incoming) {
            for (it = o->records; it; it = it->next) if (!it->name && it->local_channel == UINT_MAX) { it->local_channel = channel; break; }
        }
    } else if (code == 0x12 && o->incoming && pn_data_next(data) && pn_data_type(data) == PN_STRING) {
        pn_bytes_t name = pn_data_get_string(data);
        for (it = o->records; it; it = it->next) if (it->name && strlen(it->name) == name.size && memcmp(it->name, name.start, name.size) == 0) {
            r = it;
            if (pn_data_next(data) && pn_data_type(data) == PN_UINT) { r->remote_handle = pn_data_get_uint(data); r->remote_channel = channel; }
            break;
        }
    } else if (code == 0x13 && o->incoming) {
        unsigned i;
        if (session) art_remote_store(o, &session->flow, (const char *) o->frame + offset, o->used - offset);
        for (i = 0; i < 5 && pn_data_next(data); i++) {
            if (i == 4 && pn_data_type(data) == PN_UINT) {
                unsigned handle = pn_data_get_uint(data);
                for (it = o->records; it; it = it->next) if (it->name && it->remote_channel == channel && it->remote_handle == handle) { r = it; break; }
            }
        }
    } else if (code == 0x16 && o->incoming && pn_data_next(data) && pn_data_type(data) == PN_UINT) {
        unsigned handle = pn_data_get_uint(data);
        for (it = o->records; it; it = it->next) if (it->name && it->remote_channel == channel && it->remote_handle == handle) { r = it; break; }
    } else if (code == 0x17) r = session;
    if (r && o->incoming) art_remote_store(o, code == 0x13 ? &r->flow : code >= 0x16 ? &r->closed : &r->opened, (const char *) o->frame + offset, o->used - offset);
    pn_data_free(data);
}

/* Сохраняется только performative первого Transfer; фрагменты тела не попадают в метаданные. */
static bool art_remote_transfer_ready(art_observer *o)
{
    size_t start=(size_t)o->frame[4]*4;uint64_t code;pn_data_t *data;pn_bytes_t tag;
    unsigned channel=((unsigned)o->frame[6]<<8)|o->frame[7],handle;art_remote_record *owner;art_remote_transfer *it;
    art_meta_cursor scan;
    if(!o->incoming)return true;
    if(start>o->used)return false;
    scan.p=o->frame+start;scan.n=o->used-start;scan.pos=scan.nodes=0;
    if(!art_meta_scan(&scan,0,-1))return false;
    data=art_remote_decode((const char *)o->frame+start,scan.pos,&code);
    if(!data)return true;
    if(code!=0x14 || !pn_data_next(data) || pn_data_type(data)!=PN_UINT)goto done;
    handle=pn_data_get_uint(data);
    if(!pn_data_next(data) || !pn_data_next(data) || pn_data_type(data)!=PN_BINARY)goto done;
    tag=pn_data_get_binary(data);if(tag.size>256)goto done;
    for(owner=o->records;owner;owner=owner->next)if(owner->name && owner->remote_channel==channel && owner->remote_handle==handle)break;
    if(!owner)goto done;
    for(it=o->transfers;it;it=it->next)if(it->owner==owner && it->tag_size==tag.size && (!tag.size || memcmp(it->tag,tag.start,tag.size)==0))goto done;
    if(o->transfer_count>=ART_META_RECORDS || !(it=calloc(1,sizeof(*it)))){o->limited=true;goto done;}
    it->owner=owner;it->tag_size=tag.size;if(tag.size)memcpy(it->tag,tag.start,tag.size);
    art_remote_store(o,&it->frame,(const char *)o->frame+start,scan.pos);
    if(!it->frame.bytes){free(it);goto done;}
    it->next=o->transfers;o->transfers=it;o->transfer_count++;
done:
    pn_data_free(data);return true;
}

static bool art_remote_hex_number(const char **cursor, size_t *number, char delimiter)
{
    const char *p = *cursor; int digit; *number = 0;
    if (art_hex((unsigned char) *p) < 0) return false;
    while ((digit = art_hex((unsigned char) *p)) >= 0) {
        if (*number > (SIZE_MAX - (unsigned) digit) / 16) return false;
        *number = *number * 16 + (unsigned) digit; p++;
    }
    if (*p != delimiter) return false;
    *cursor = p + 1; return true;
}

static void art_remote_log(intptr_t context, pn_log_subsystem_t subsystem, pn_log_level_t level, const char *message)
{
    art_observer *o = (art_observer *) context;
    const char *p; size_t offset, size, count, i;
    if (!(subsystem & PN_SUBSYSTEM_IO) || level != PN_LEVEL_RAW || o->limited) return;
    if (!((message[0] == '<' && message[1] == '-') || (message[0] == '-' && message[1] == '>'))) {
        if (message[0] == '"') o->limited = true;
        return;
    }
    p = message + 2;
    if (!art_remote_hex_number(&p, &offset, '/') || !art_remote_hex_number(&p, &size, ':') || *p++ != ' ') { o->limited = true; return; }
    if (size < 8) {
        if (offset == 0) {
            o->expected = 0; o->used = 0;
            if (size > ART_META_FRAME && strlen(p) >= 33 && !(p[24] == '0' && p[25] == '0' && p[27] == '5' && p[28] == '3' && p[30] == '1' && p[31] == '4')) o->limited = true;
        }
        return;
    }
    if (offset == 0) { o->expected = size; o->used = 0; o->incoming = message[0] == '<'; }
    if (o->expected != size || o->used != offset || offset > size) return;
    count = size - offset; if (count > 16) count = 16;
    if(count>ART_META_FRAME-o->used){o->limited=true;o->used=o->expected=0;return;}
    if (strlen(p) < count * 3) { o->limited = true; return; }
    for (i = 0; i < count; i++) {
        int high = art_hex((unsigned char) p[0]), low = art_hex((unsigned char) p[1]);
        if (high < 0 || low < 0 || p[2] != ' ') { o->limited = true; return; }
        o->frame[o->used++] = (unsigned char) ((high << 4) | low); p += 3;
    }
    if (o->used >= 8 && o->frame[5] != 0) { memset(o->frame, 0, o->used); o->expected = o->used = 0; return; }
    {
        size_t start = (size_t) o->frame[4] * 4;
        bool transfer = false;
        if (start >= 8 && o->used >= start + 3 && o->frame[start] == 0) {
            if (o->frame[start + 1] == 0x53 && o->frame[start + 2] == 0x14) transfer = true;
            if (o->frame[start + 1] == 0x80 && o->used >= start + 10) {
                uint64_t descriptor = 0; unsigned j;
                for (j = 0; j < 8; j++) descriptor = (descriptor << 8) | o->frame[start + 2 + j];
                transfer = descriptor == 0x14;
            }
        }
        if (transfer && art_remote_transfer_ready(o)) { memset(o->frame, 0, o->used); o->expected = o->used = 0; return; }
        if (!transfer && size>ART_META_FRAME && o->used>=start+10) {o->limited=true;memset(o->frame,0,o->used);o->expected=o->used=0;return;}
    }
    if (o->used == size) art_remote_frame_ready(o);
}

bool art_remote_init(art_object *c, pn_transport_t *transport)
{
    pn_logger_t *logger;
    if (!art_option_bool(c, "capturePeer")) return true;
    /* Proton 0.37 не публикует входящий RAW: вместо восстановления по тексту используются геттеры. */
    if (PN_VERSION_MAJOR == 0 && PN_VERSION_MINOR < 40) return true;
    c->as.connection->observer = calloc(1, sizeof(art_observer));
    if (!c->as.connection->observer) { art_throw("Не удалось выделить контекст метаданных AMQP"); return false; }
    logger = pn_transport_logger(transport);
    pn_logger_reset_mask(logger, PN_SUBSYSTEM_ALL, PN_LEVEL_ALL);
    pn_logger_set_log_sink(logger, art_remote_log, (intptr_t) c->as.connection->observer);
    pn_logger_set_mask(logger, PN_SUBSYSTEM_IO, PN_LEVEL_RAW);
    return true;
}

void art_remote_register(art_object *c, art_object *endpoint, const char *name)
{
    art_observer *o = c->as.connection->observer;
    art_remote_record *r;
    if (!o || o->limited) return;
    if (o->count >= ART_META_RECORDS || !(r = calloc(1, sizeof(*r)))) { o->limited = true; return; }
    if (name) {
        r->name = malloc(strlen(name) + 1);
        if (!r->name) { free(r); o->limited = true; return; }
        memcpy(r->name, name, strlen(name) + 1);
    }
    r->session = endpoint->as.endpoint->session;
    r->local_channel = r->remote_channel = r->remote_handle = UINT_MAX;
    r->next = o->records; o->records = r; o->count++;
    endpoint->as.endpoint->remote = r;
}

void art_remote_forget(art_object *c, art_object *endpoint)
{
    art_observer *o = c->as.connection ? c->as.connection->observer : NULL;
    art_remote_record **cursor;
    if (!o || !endpoint->as.endpoint->remote) { endpoint->as.endpoint->remote = NULL; return; }
    for (cursor = &o->records; *cursor; cursor = &(*cursor)->next) if (*cursor == endpoint->as.endpoint->remote) {
        art_remote_record *r = *cursor; *cursor = r->next;
        {art_remote_transfer **at=&o->transfers;while(*at){art_remote_transfer *item=*at;if(item->owner==r){*at=item->next;art_remote_frame_free(o,&item->frame);free(item);o->transfer_count--;}else at=&item->next;}}
        art_remote_frame_free(o, &r->opened); art_remote_frame_free(o, &r->flow); art_remote_frame_free(o, &r->closed);
        free(r->name); free(r); o->count--; break;
    }
    endpoint->as.endpoint->remote = NULL;
}
void art_remote_destroy(art_observer *o)
{
    if (!o) return;
    while(o->transfers){art_remote_transfer *item=o->transfers;o->transfers=item->next;free(item->frame.bytes);free(item);}
    while (o->records) {
        art_remote_record *r = o->records; o->records = r->next;
        free(r->opened.bytes); free(r->flow.bytes); free(r->closed.bytes); free(r->name); free(r);
    }
    free(o->root.opened.bytes); free(o->root.flow.bytes); free(o->root.closed.bytes); free(o);
}

static const char *art_remote_type(pn_type_t type)
{
    switch (type) {
        case PN_NULL: return "null"; case PN_BOOL: return "bool"; case PN_UBYTE: return "ubyte";
        case PN_BYTE: return "byte"; case PN_USHORT: return "ushort"; case PN_SHORT: return "short";
        case PN_UINT: return "uint"; case PN_INT: return "int"; case PN_CHAR: return "char";
        case PN_ULONG: return "ulong"; case PN_LONG: return "long"; case PN_TIMESTAMP: return "timestamp";
        case PN_FLOAT: return "float"; case PN_DOUBLE: return "double"; case PN_DECIMAL32: return "decimal32";
        case PN_DECIMAL64: return "decimal64"; case PN_DECIMAL128: return "decimal128"; case PN_UUID: return "uuid";
        case PN_BINARY: return "binary"; case PN_STRING: return "string"; case PN_SYMBOL: return "symbol";
        case PN_DESCRIBED: return "described"; case PN_ARRAY: return "array"; case PN_LIST: return "list";
        case PN_MAP: return "map"; default: return "unknown";
    }
}

/* Карты представлены парами: PHP не приводит AMQP-ключи разных типов к int/string. */
bool art_typed_from_data(pn_data_t *data, zval *output, unsigned depth, size_t *nodes)
{
    pn_type_t type = pn_data_type(data);
    pn_atom_t atom;
    char text[64];
    zval value;
    bool compound = type == PN_LIST || type == PN_MAP || type == PN_ARRAY || type == PN_DESCRIBED;
    array_init(output);
    if (depth > 24 || (*nodes)++ >= 4096) return false;
    add_assoc_string(output, "type", art_remote_type(type));
    if (compound) {
        bool described = type == PN_ARRAY && pn_data_is_array_described(data);
        if (type == PN_ARRAY) {
            add_assoc_string(output, "elementType", art_remote_type(pn_data_get_array_type(data)));
            add_assoc_bool(output, "described", described);
        }
        array_init(&value);
        if (!pn_data_enter(data)) { zval_ptr_dtor(&value); return false; }
        if (described && pn_data_next(data)) {
            zval descriptor;
            if (!art_typed_from_data(data, &descriptor, depth + 1, nodes)) { zval_ptr_dtor(&descriptor); zval_ptr_dtor(&value); return false; }
            add_assoc_zval(output, "descriptor", &descriptor);
        }
        while (pn_data_next(data)) {
            zval child;
            if (!art_typed_from_data(data, &child, depth + 1, nodes)) { zval_ptr_dtor(&child); zval_ptr_dtor(&value); return false; }
            if (type == PN_MAP) {
                zval pair, item;
                array_init(&pair); add_next_index_zval(&pair, &child);
                if (!pn_data_next(data)) { zval_ptr_dtor(&pair); zval_ptr_dtor(&value); return false; }
                if (!art_typed_from_data(data, &item, depth + 1, nodes)) { zval_ptr_dtor(&item); zval_ptr_dtor(&pair); zval_ptr_dtor(&value); return false; }
                add_next_index_zval(&pair, &item); add_next_index_zval(&value, &pair);
            } else add_next_index_zval(&value, &child);
        }
        (void) pn_data_exit(data); add_assoc_zval(output, "value", &value); return true;
    }
    atom = pn_data_get_atom(data);
    switch (type) {
        case PN_NULL: add_assoc_null(output, "value"); return true;
        case PN_BOOL: add_assoc_bool(output, "value", atom.u.as_bool); return true;
        case PN_UBYTE: (void) snprintf(text, sizeof(text), "%u", (unsigned) atom.u.as_ubyte); break;
        case PN_USHORT: (void) snprintf(text, sizeof(text), "%u", (unsigned) atom.u.as_ushort); break;
        case PN_UINT: (void) snprintf(text, sizeof(text), "%llu", (unsigned long long) atom.u.as_uint); break;
        case PN_ULONG: (void) snprintf(text, sizeof(text), "%llu", (unsigned long long) atom.u.as_ulong); break;
        case PN_BYTE: (void) snprintf(text, sizeof(text), "%d", (int) atom.u.as_byte); break;
        case PN_SHORT: (void) snprintf(text, sizeof(text), "%d", (int) atom.u.as_short); break;
        case PN_INT: (void) snprintf(text, sizeof(text), "%lld", (long long) atom.u.as_int); break;
        case PN_LONG: (void) snprintf(text, sizeof(text), "%lld", (long long) atom.u.as_long); break;
        case PN_TIMESTAMP: (void) snprintf(text, sizeof(text), "%lld", (long long) atom.u.as_timestamp); break;
        case PN_CHAR: (void) snprintf(text, sizeof(text), "%llu", (unsigned long long) atom.u.as_char); break;
        case PN_FLOAT: {
            uint32_t bits = 0;
            if (sizeof(atom.u.as_float) != sizeof(bits)) return false;
            memcpy(&bits, &atom.u.as_float, sizeof(bits));
            (void) snprintf(text, sizeof(text), "%08llx", (unsigned long long) bits); break;
        }
        case PN_DOUBLE: {
            uint64_t bits = 0;
            if (sizeof(atom.u.as_double) != sizeof(bits)) return false;
            memcpy(&bits, &atom.u.as_double, sizeof(bits));
            (void) snprintf(text, sizeof(text), "%016llx", (unsigned long long) bits); break;
        }
        case PN_DECIMAL32: (void) snprintf(text, sizeof(text), "%08llx", (unsigned long long) atom.u.as_decimal32); break;
        case PN_DECIMAL64: (void) snprintf(text, sizeof(text), "%016llx", (unsigned long long) atom.u.as_decimal64); break;
        case PN_UUID: add_assoc_stringl(output, "value", (const char *) atom.u.as_uuid.bytes, 16); return true;
        case PN_DECIMAL128: add_assoc_stringl(output, "value", (const char *) atom.u.as_decimal128.bytes, 16); return true;
        case PN_BINARY: case PN_STRING: case PN_SYMBOL:
            add_assoc_stringl(output, "value", atom.u.as_bytes.start ? atom.u.as_bytes.start : "", atom.u.as_bytes.size); return true;
        default: return false;
    }
    add_assoc_string(output, "value", text); return true;
}

static const char *const art_open_fields[] = {"container-id", "hostname", "max-frame-size", "channel-max", "idle-time-out", "outgoing-locales", "incoming-locales", "offered-capabilities", "desired-capabilities", "properties"};
static const char *const art_begin_fields[] = {"remote-channel", "next-outgoing-id", "incoming-window", "outgoing-window", "handle-max", "offered-capabilities", "desired-capabilities", "properties"};
static const char *const art_attach_fields[] = {"name", "handle", "role", "snd-settle-mode", "rcv-settle-mode", "source", "target", "unsettled", "incomplete-unsettled", "initial-delivery-count", "max-message-size", "offered-capabilities", "desired-capabilities", "properties"};
static const char *const art_flow_fields[] = {"next-incoming-id", "incoming-window", "next-outgoing-id", "outgoing-window", "handle", "delivery-count", "link-credit", "available", "drain", "echo", "properties"};
static const char *const art_transfer_fields[]={"handle","delivery-id","delivery-tag","message-format","settled","more","rcv-settle-mode","state","resume","aborted","batchable"};
static const char *const art_detach_fields[] = {"handle", "closed", "error"};
static const char *const art_close_fields[] = {"error"};

static void art_remote_field(zval *fields, const char *name, const char *status, const char *source, zval *value)
{
    zval row; array_init(&row);
    add_assoc_string(&row, "status", status); add_assoc_string(&row, "source", source);
    if (value) add_assoc_zval(&row, "value", value); else add_assoc_null(&row, "value");
    add_assoc_zval(fields, name, &row);
}

static void art_remote_default(uint64_t code, unsigned index, zval *field)
{
    const char *type = NULL, *value = NULL;
    if (code == 0x10 && index == 2) { type = "uint"; value = "4294967295"; }
    if (code == 0x10 && index == 3) { type = "ushort"; value = "65535"; }
    if (code == 0x11 && index == 4) { type = "uint"; value = "4294967295"; }
    if (code == 0x14 && index == 3) { type="uint";value="0"; }
    if (code == 0x14 && (index == 4 || index == 5 || index == 8 || index == 9 || index == 10)) type="bool";
    if (code == 0x12 && index == 3) { type = "ubyte"; value = "2"; }
    if (code == 0x12 && index == 4) { type = "ubyte"; value = "0"; }
    if ((code == 0x12 && index == 8) || (code == 0x13 && (index == 8 || index == 9)) || (code == 0x16 && index == 1)) type = "bool";
    if (!type) { ZVAL_NULL(field); return; }
    array_init(field); add_assoc_string(field, "type", type);
    if (value) add_assoc_string(field, "value", value); else add_assoc_bool(field, "value", false);
}

static void art_remote_frame_snapshot(art_remote_frame *frame, uint64_t expected, bool limited, zval *output)
{
    const char *const *names;
    size_t count, i;
    uint64_t code = expected;
    pn_data_t *data = NULL;
    zval fields;
    if (expected == 0x10) { names = art_open_fields; count = sizeof(art_open_fields) / sizeof(*names); }
    else if (expected == 0x11) { names = art_begin_fields; count = sizeof(art_begin_fields) / sizeof(*names); }
    else if (expected == 0x12) { names = art_attach_fields; count = sizeof(art_attach_fields) / sizeof(*names); }
    else if (expected == 0x13) { names = art_flow_fields; count = sizeof(art_flow_fields) / sizeof(*names); }
    else if (expected == 0x14) { names=art_transfer_fields;count=sizeof(art_transfer_fields)/sizeof(*names); }
    else if (expected == 0x16) { names = art_detach_fields; count = sizeof(art_detach_fields) / sizeof(*names); }
    else { names = art_close_fields; count = 1; }
    array_init(output); array_init(&fields);
    if (!limited && frame && frame->bytes) data = art_remote_decode(frame->bytes, frame->length, &code);
    add_assoc_string(output, "source", data ? "wire" : "unavailable");
    add_assoc_string(output, "reason", data ? "captured" : limited ? "capture-limit-or-format" : "not-captured");
    if (data) {
        char number[32]; (void) snprintf(number, sizeof(number), "%llu", (unsigned long long) frame->revision);
        add_assoc_string(output, "revision", number);
        (void) snprintf(number, sizeof(number), "%llu", (unsigned long long) frame->observed);
        add_assoc_string(output, "observedAtMs", number); add_assoc_long(output, "channel", (zend_long) frame->channel);
        add_assoc_stringl(output, "encoded", frame->bytes, frame->length);
    } else { add_assoc_null(output, "revision"); add_assoc_null(output, "encoded"); }
    for (i = 0; i < count; i++) {
        zval value;
        const char *status = "unavailable", *source = "unavailable";
        bool present = data && pn_data_next(data);
        ZVAL_NULL(&value);
        if (data) {
            source = "wire";
            if (present) {
                size_t nodes = 0;
                status = pn_data_type(data) == PN_NULL ? "null" : "present";
                if (!art_typed_from_data(data, &value, 0, &nodes)) { zval_ptr_dtor(&value); ZVAL_NULL(&value); status = "unavailable"; }
            } else status = "absent";
            if (!present || (present && pn_data_type(data) == PN_NULL)) {
                zval effective; art_remote_default(code, (unsigned) i, &effective);
                if (Z_TYPE(effective) != IS_NULL) {
                    if (!present) { zval_ptr_dtor(&value); ZVAL_COPY_VALUE(&value, &effective); status = "default"; source = "amqp-default"; }
                    else {
                        zval row; array_init(&row);
                        add_assoc_string(&row, "status", "null"); add_assoc_string(&row, "source", "wire");
                        add_assoc_zval(&row, "value", &value); add_assoc_zval(&row, "effective", &effective);
                        add_assoc_zval(&fields, names[i], &row); continue;
                    }
                }
            }
        }
        art_remote_field(&fields, names[i], status, source, &value);
    }
    /* Неизвестные будущие поля списка доступны без потери типов и порядка. */
    {
        zval extra; array_init(&extra);
        while (data && pn_data_next(data)) {
            zval value; size_t nodes = 0;
            if (!art_typed_from_data(data, &value, 0, &nodes)) { zval_ptr_dtor(&value); break; }
            add_next_index_zval(&extra, &value);
        }
        add_assoc_zval(output, "extra", &extra);
    }
    add_assoc_zval(output, "fields", &fields);
    if (data) pn_data_free(data);
}

/* Снимок переносится в Delivery один раз, после чего запись освобождает общий бюджет наблюдателя. */
void art_remote_delivery(art_object *receiver,pn_delivery_t *delivery,zval *output)
{
    art_object *c=art_connection_of(receiver);art_observer *o=c && c->as.connection?c->as.connection->observer:NULL;
    pn_delivery_tag_t tag=pn_delivery_tag(delivery);art_remote_transfer **at;
    if(o && receiver->as.endpoint && receiver->as.endpoint->remote)for(at=&o->transfers;*at;at=&(*at)->next){
        art_remote_transfer *item=*at;
        if(item->owner==receiver->as.endpoint->remote && item->tag_size==tag.size && (!tag.size || memcmp(item->tag,tag.start,tag.size)==0)){
            art_remote_frame_snapshot(&item->frame,0x14,false,output);*at=item->next;
            art_remote_frame_free(o,&item->frame);free(item);o->transfer_count--;return;
        }
    }
    art_remote_frame_snapshot(NULL,0x14,o && o->limited,output);
}

static void art_remote_available_string(zval *fields, const char *name, const char *type, const char *value)
{
    zval node;
    if (!value) return;
    array_init(&node); add_assoc_string(&node, "type", type); add_assoc_string(&node, "value", value);
    art_remote_field(fields, name, "available", "proton", &node);
}
static void art_remote_stream_field(zval *state, zval *crypto, const char *name, const char *key)
{
    zval *value = zend_hash_str_find(Z_ARRVAL_P(crypto), key, strlen(key));
    if (value && Z_TYPE_P(value) == IS_STRING) {
        zval node; array_init(&node); add_assoc_string(&node, "type", "string");
        add_assoc_str(&node, "value", zend_string_copy(Z_STR_P(value)));
        art_remote_field(state, name, "available", "php-stream", &node);
    } else art_remote_field(state, name, "unavailable", "unavailable", NULL);
}
static void art_remote_available_number(zval *fields, const char *name, const char *type, uint64_t value)
{
    zval node; char text[32];
    (void) snprintf(text, sizeof(text), "%llu", (unsigned long long) value);
    array_init(&node); add_assoc_string(&node, "type", type); add_assoc_string(&node, "value", text);
    art_remote_field(fields, name, "available", "proton", &node);
}
static void art_remote_available_data(zval *fields, const char *name, pn_data_t *data)
{
    zval node; size_t nodes = 0;
    pn_handle_t point;
    if (!data) return;
    point = pn_data_point(data);
    pn_data_rewind(data);
    if (pn_data_next(data)) {
        if (art_typed_from_data(data, &node, 0, &nodes)) art_remote_field(fields, name, "available", "proton", &node);
        else zval_ptr_dtor(&node);
    }
    (void) pn_data_restore(data, point);
}

static void art_remote_condition_snapshot(pn_condition_t *condition, zval *output)
{
    array_init(output);
    add_assoc_string(output, "source", "proton");
    add_assoc_bool(output, "set", condition && pn_condition_is_set(condition));
    if (condition && pn_condition_is_set(condition)) {
        art_remote_available_string(output, "name", "symbol", pn_condition_get_name(condition));
        art_remote_available_string(output, "description", "string", pn_condition_get_description(condition));
        art_remote_available_data(output, "info", pn_condition_info(condition));
    }
}

static void art_remote_terminus_snapshot(pn_terminus_t *terminus, zval *output)
{
    pn_expiry_policy_t expiry;
    zval dynamic;
    array_init(output);
    if (!terminus || pn_terminus_get_type(terminus) == PN_UNSPECIFIED) return;
    art_remote_available_string(output, "address", "string", pn_terminus_get_address(terminus));
    art_remote_available_number(output, "durable", "uint", pn_terminus_get_durability(terminus));
    art_remote_available_number(output, "timeout", "uint", pn_terminus_get_timeout(terminus));
    array_init(&dynamic); add_assoc_string(&dynamic, "type", "bool"); add_assoc_bool(&dynamic, "value", pn_terminus_is_dynamic(terminus));
    art_remote_field(output, "dynamic", "available", "proton", &dynamic);
    expiry = pn_terminus_get_expiry_policy(terminus);
    art_remote_available_string(output, "expiry-policy", "symbol", expiry == PN_EXPIRE_WITH_LINK ? "link-detach" : expiry == PN_EXPIRE_WITH_SESSION ? "session-end" : expiry == PN_EXPIRE_WITH_CONNECTION ? "connection-close" : "never");
    art_remote_available_data(output, "dynamic-node-properties", pn_terminus_properties(terminus));
    art_remote_available_data(output, "capabilities", pn_terminus_capabilities(terminus));
    art_remote_available_data(output, "outcomes", pn_terminus_outcomes(terminus));
    if (pn_terminus_get_type(terminus) == PN_SOURCE) {
        pn_distribution_mode_t mode = pn_terminus_get_distribution_mode(terminus);
        if (mode != PN_DIST_MODE_UNSPECIFIED) art_remote_available_string(output, "distribution-mode", "symbol", mode == PN_DIST_MODE_COPY ? "copy" : "move");
        art_remote_available_data(output, "filter", pn_terminus_filter(terminus));
    }
}

void art_remote_snapshot(art_object *o)
{
    art_object *c;
    art_observer *observer;
    art_remote_record *record;
    bool connection = o->std.ce == art_connection_ce, session = o->std.ce == art_session_ce;
    pn_transport_t *transport;
    zval result, opened, flow, closed, condition;
    if (!connection && Z_ISUNDEF(o->refs[ART_REF_PARENT])) return;
    c = connection ? o : !Z_ISUNDEF(o->refs[ART_REF_ROOT]) ? ART_OBJ(&o->refs[ART_REF_ROOT]) : ART_OBJ(&o->refs[ART_REF_PARENT]);
    if (!c || c->std.ce != art_connection_ce || !c->as.connection || !c->as.connection->connection) return;
    observer = c->as.connection->observer;
    record = observer ? (connection ? &observer->root : o->as.endpoint->remote) : NULL;
    transport = pn_connection_transport(c->as.connection->connection);
    if (!transport && !observer && !Z_ISUNDEF(o->refs[ART_REF_REMOTE])) return;
    array_init(&result);
    add_assoc_string(&result, "capture", observer ? observer->limited ? "limited" : observer->root.opened.bytes ? "wire" : "pending" : art_option_bool(c, "capturePeer") ? "unsupported" : "disabled");
    add_assoc_string(&result, "captureReason", observer ? observer->limited ? "limit-or-format" : "proton-raw" : art_option_bool(c, "capturePeer") ? "proton-before-0.40-has-no-incoming-raw" : "disabled");
    art_remote_frame_snapshot(record ? &record->opened : NULL, connection ? 0x10 : session ? 0x11 : 0x12, observer && observer->limited, &opened);
    if (!observer && transport) {
        zval *fields = zend_hash_str_find(Z_ARRVAL(opened), "fields", sizeof("fields") - 1);
        if (connection) {
            art_remote_available_string(fields, "container-id", "string", pn_connection_remote_container(c->as.connection->connection));
            art_remote_available_string(fields, "hostname", "string", pn_connection_remote_hostname(c->as.connection->connection));
            art_remote_available_number(fields, "max-frame-size", "uint", pn_transport_get_remote_max_frame(transport));
            art_remote_available_number(fields, "channel-max", "ushort", pn_transport_remote_channel_max(transport));
            art_remote_available_number(fields, "idle-time-out", "uint", pn_transport_get_remote_idle_timeout(transport));
            art_remote_available_data(fields, "properties", pn_connection_remote_properties(c->as.connection->connection));
            art_remote_available_data(fields, "offered-capabilities", pn_connection_remote_offered_capabilities(c->as.connection->connection));
            art_remote_available_data(fields, "desired-capabilities", pn_connection_remote_desired_capabilities(c->as.connection->connection));
        } else if (!session && o->as.endpoint->link) {
            art_remote_available_number(fields, "snd-settle-mode", "ubyte", pn_link_remote_snd_settle_mode(o->as.endpoint->link));
            art_remote_available_number(fields, "rcv-settle-mode", "ubyte", pn_link_remote_rcv_settle_mode(o->as.endpoint->link));
            art_remote_available_number(fields, "max-message-size", "ulong", pn_link_remote_max_message_size(o->as.endpoint->link));
            art_remote_available_data(fields, "properties", pn_link_remote_properties(o->as.endpoint->link));
        }
    }
    add_assoc_zval(&result, connection ? "open" : session ? "begin" : "attach", &opened);
    art_remote_frame_snapshot(record ? &record->closed : NULL, connection ? 0x18 : session ? 0x17 : 0x16, observer && observer->limited, &closed);
    add_assoc_zval(&result, connection ? "close" : session ? "end" : "detach", &closed);
    if (!connection) {
        art_remote_frame_snapshot(record ? &record->flow : NULL, 0x13, observer && observer->limited, &flow);
        add_assoc_zval(&result, "flow", &flow);
        {
            zval computed; array_init(&computed);
            add_assoc_string(&computed, "source", "proton-computed");
            if (!session && o->as.endpoint->link) {
                zval source, target;
                add_assoc_long(&computed, "remote-credit", pn_link_remote_credit(o->as.endpoint->link));
                add_assoc_long(&computed, "local-credit", pn_link_credit(o->as.endpoint->link));
                art_remote_terminus_snapshot(pn_link_remote_source(o->as.endpoint->link), &source);
                art_remote_terminus_snapshot(pn_link_remote_target(o->as.endpoint->link), &target);
                add_assoc_zval(&result, "proton-source", &source); add_assoc_zval(&result, "proton-target", &target);
            }
            add_assoc_zval(&result, "computed", &computed);
        }
    }
    art_remote_condition_snapshot(connection ? pn_connection_remote_condition(c->as.connection->connection) : session ?
        pn_session_remote_condition(o->as.endpoint->session) : o->as.endpoint->link ? pn_link_remote_condition(o->as.endpoint->link) : NULL, &condition);
    add_assoc_zval(&result, "condition", &condition);
    if (connection && transport) {
        zval state, error; char protocol[128], cipher[256];
        const char *mechanism = pn_sasl_get_mech(pn_sasl(transport));
        array_init(&state);
        art_remote_available_string(&state, "sasl-mechanism", "symbol", mechanism);
        add_assoc_bool(&state, "authenticated", pn_transport_is_authenticated(transport));
        add_assoc_string(&state, "source", c->as.connection->websocket ? "php-stream-and-proton" : "proton");
        add_assoc_bool(&state, "encrypted", c->as.connection->websocket ? false : pn_transport_is_encrypted(transport));
        if (!c->as.connection->websocket && pn_ssl_get_protocol_name(pn_ssl(transport), protocol, sizeof(protocol))) art_remote_available_string(&state, "tls-protocol", "string", protocol);
        else art_remote_field(&state, "tls-protocol", "unavailable", "unavailable", NULL);
        if (!c->as.connection->websocket && pn_ssl_get_cipher_name(pn_ssl(transport), cipher, sizeof(cipher))) art_remote_available_string(&state, "tls-cipher", "string", cipher);
        else art_remote_field(&state, "tls-cipher", "unavailable", "unavailable", NULL);
        if (c->as.connection->websocket) {
            zval crypto;
            add_assoc_bool(&state, "encrypted", art_websocket_security(c, &crypto));
            art_remote_stream_field(&state, &crypto, "tls-protocol", "protocol");
            art_remote_stream_field(&state, &crypto, "tls-cipher", "cipher_name");
            zval_ptr_dtor(&crypto);
        }
        art_remote_condition_snapshot(pn_transport_condition(transport), &error); add_assoc_zval(&state, "condition", &error);
        add_assoc_zval(&result, "transport", &state);
    }
    if (connection && !transport && !Z_ISUNDEF(o->refs[ART_REF_REMOTE])) {
        zval *state = zend_hash_str_find(Z_ARRVAL(o->refs[ART_REF_REMOTE]), "transport", sizeof("transport") - 1);
        if (state) { zval copy; ZVAL_COPY(&copy, state); add_assoc_zval(&result, "transport", &copy); }
    }
    if (!Z_ISUNDEF(o->refs[ART_REF_REMOTE])) zval_ptr_dtor(&o->refs[ART_REF_REMOTE]);
    ZVAL_COPY_VALUE(&o->refs[ART_REF_REMOTE], &result);
}

void art_remote_refresh(art_object *c)
{
    pn_session_t *session; pn_link_t *link;
    if (!c->as.connection || !c->as.connection->connection) return;
    art_remote_snapshot(c);
    for (session = pn_session_head(c->as.connection->connection, 0); session; session = pn_session_next(session, 0)) {
        art_object *o = pn_session_get_context(session); if (o && o->std.ce == art_session_ce) art_remote_snapshot(o);
    }
    for (link = pn_link_head(c->as.connection->connection, 0); link; link = pn_link_next(link, 0)) {
        art_object *o = pn_link_get_context(link); if (o && (o->std.ce == art_sender_ce || o->std.ce == art_receiver_ce)) art_remote_snapshot(o);
    }
}

/** Возвращает независимый снимок последнего наблюдаемого состояния; сетевого ожидания нет. */
PHP_METHOD(Artemis_Endpoint, getRemoteInfo)
{
    art_object *o = ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_NONE();
    art_remote_snapshot(o);
    if (Z_ISUNDEF(o->refs[ART_REF_REMOTE])) {
        array_init(return_value); add_assoc_string(return_value, "capture", "unavailable"); return;
    }
    RETURN_ZVAL(&o->refs[ART_REF_REMOTE], 1, 0);
}
