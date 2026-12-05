#include "artemis_core.h"
/* Заголовки hash включают RNG PHP с определённым стандартом отрицанием unsigned. */
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4146 4244 4267)
#endif
#include "ext/hash/php_hash.h"
#include "ext/hash/php_hash_sha.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

/* В пуле нет zval, zend_string, PHP streams или указателей на объекты прошедшего запроса. */
struct art_pool_entry {
    art_connection_state native;
    uint64_t returned;
    art_pool_entry *next;
};

static void art_pool_destroy(art_pool_entry *entry)
{
    if (entry->native.proactor) pn_proactor_free(entry->native.proactor);
    if (entry->native.ssl_domain) pn_ssl_domain_free(entry->native.ssl_domain);
    art_remote_destroy(entry->native.observer);
    pefree(entry, 1);
}

void art_pool_clear(art_pool_entry **pool, size_t *count)
{
    art_pool_entry *entry = *pool;
    while (entry) {
        art_pool_entry *next = entry->next;
        art_pool_destroy(entry); entry = next;
    }
    *pool = NULL; *count = 0;
}

void art_pool_shutdown(void)
{
    art_pool_clear(&ART_G(pool), &ART_G(pool_count));
}

/* TTL учитывает idle timeout; без фонового потока просроченное соединение пересоздаётся при checkout. */
static void art_pool_expire(void)
{
    art_pool_entry **cursor = &ART_G(pool);
    uint64_t now = (uint64_t) pn_proactor_now_64();
    while (*cursor) {
        art_pool_entry *entry = *cursor;
        if (now - entry->returned >= 15000) {
            *cursor = entry->next; ART_G(pool_count)--; art_pool_destroy(entry);
        } else cursor = &entry->next;
    }
}

/* Длины записываются перед байтами: разные комбинации полей не имеют одинакового представления. */
static void art_pool_hash_bytes(PHP_SHA256_CTX *hash, const char *bytes, size_t length)
{
    unsigned char encoded[8];
    uint64_t size = (uint64_t) length;
    unsigned i;
    for (i = 0; i < 8; i++) encoded[i] = (unsigned char) (size >> (i * 8));
    PHP_SHA256Update(hash, encoded, sizeof(encoded));
    if (length) PHP_SHA256Update(hash, (const unsigned char *) bytes, length);
}

static void art_pool_hash_string(PHP_SHA256_CTX *hash, zend_string *value)
{
    art_pool_hash_bytes(hash, value ? ZSTR_VAL(value) : "", value ? ZSTR_LEN(value) : 0);
}

/* Ключ зависит от учётных данных и всех параметров; в persistent-памяти остаётся только SHA-256. */
static bool art_pool_id(art_object *c, zend_string *name, zend_string *host, zend_long port,
    zend_string *username, zend_string *password, unsigned char output[32])
{
    static const char *names[] = { "tls", "caFile", "certFile", "keyFile", "keyPassword", "peerName", "allowInsecureAuth",
        "idleTimeoutMs", "maxMessageBytes", "maxProperties", "prefetch", "maxUnsettled", "maxBufferedBytes", "routingType",
        "amqpHostname", "saslMechanism", "capturePeer" };
    PHP_SHA256_CTX hash;
    size_t i;
    char number[64];
    PHP_SHA256Init(&hash);
    art_pool_hash_string(&hash, name); art_pool_hash_string(&hash, host);
    art_pool_hash_string(&hash, username); art_pool_hash_string(&hash, password);
    (void) snprintf(number, sizeof(number), "%ld", (long) port); art_pool_hash_bytes(&hash, number, strlen(number));
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        zval *value = art_option(c, names[i]);
        unsigned char type = value ? (unsigned char) Z_TYPE_P(value) : 0;
        const char *text = "unset";
        PHP_SHA256Update(&hash, &type, 1);
        if (value) {
            if (Z_TYPE_P(value) == IS_STRING) text = Z_STRVAL_P(value);
            else if (Z_TYPE_P(value) == IS_LONG) { (void) snprintf(number, sizeof(number), "%ld", (long) Z_LVAL_P(value)); text = number; }
            else text = Z_TYPE_P(value) == IS_TRUE ? "true" : "false";
        }
        art_pool_hash_bytes(&hash, text, strlen(text));
        if (value && Z_TYPE_P(value) == IS_STRING &&
            (strcmp(names[i], "caFile") == 0 || strcmp(names[i], "certFile") == 0 || strcmp(names[i], "keyFile") == 0)) {
            unsigned char buffer[4096];
            unsigned char digest[32];
            PHP_SHA256_CTX file_hash;
            size_t total = 0, length;
            FILE *file = VCWD_FOPEN(Z_STRVAL_P(value), "rb");
            bool valid = true;
            if (!file) { art_throw("Не удалось прочитать сертификат или ключ для persistent-пула"); return false; }
            PHP_SHA256Init(&file_hash);
            while ((length = fread(buffer, 1, sizeof(buffer), file)) > 0) {
                if (length > ART_MAX_MESSAGE - total) { valid = false; break; }
                total += length;
                PHP_SHA256Update(&file_hash, buffer, length);
            }
            if (ferror(file)) valid = false;
            (void) fclose(file);
            {
                volatile unsigned char *wipe = buffer;
                size_t j;
                for (j = 0; j < sizeof(buffer); j++) wipe[j] = 0;
            }
            if (!valid) { art_throw("Файл сертификата или ключа не читается либо превышает 16 МиБ"); return false; }
            PHP_SHA256Final(digest, &file_hash);
            art_pool_hash_bytes(&hash, (const char *) digest, sizeof(digest));
        }
    }
    PHP_SHA256Final(output, &hash);
    return true;
}

static bool art_pool_take(art_object *c, const unsigned char id[32])
{
    art_pool_entry **cursor = &ART_G(pool);
    art_pool_expire();
    while (*cursor) {
        art_pool_entry *entry = *cursor;
        if (memcmp(entry->native.pool_id, id, 32) == 0) {
            zend_long timeout = c->as.connection->timeout;
            *cursor = entry->next; ART_G(pool_count)--;
            *c->as.connection = entry->native; c->as.connection->timeout = timeout;
            pefree(entry, 1); c->active = true;
            return true;
        }
        cursor = &entry->next;
    }
    return false;
}

/* Реальный обмен BEGIN подтверждает живость транспорта до передачи аренды приложению. */
static bool art_pool_probe(zval *connection)
{
    zval session;
    art_object *c = ART_OBJ(connection);
    ZVAL_UNDEF(&session);
    art_session_create(connection, &session);
    if (!Z_ISUNDEF(session)) zval_ptr_dtor(&session);
    if (!EG(exception)) return true;
    zend_clear_exception();
    art_disconnect(c);
    if (c->error) { zend_string_release(c->error); c->error = NULL; }
    if (c->condition) { zend_string_release(c->condition); c->condition = NULL; }
    c->failed = false; c->as.connection->used = false; c->as.connection->remote_closed = false;
    return false;
}

/** Арендует проверенное TCP/TLS-соединение из локального пула потока либо открывает новое. */
PHP_METHOD(Artemis_Connection, persistent)
{
    zend_string *name = NULL, *host = NULL, *username = NULL, *password = NULL;
    zend_long port = 5672, timeout = 5000;
    zval *options = NULL;
    unsigned char id[32];
    art_object *c;
    ZEND_PARSE_PARAMETERS_START(2, 7)
        Z_PARAM_STR(name)
        Z_PARAM_STR(host)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(port)
        Z_PARAM_STR(username)
        Z_PARAM_STR(password)
        Z_PARAM_LONG(timeout)
        Z_PARAM_OBJECT_OF_CLASS_EX(options, art_options_ce, 1, 0)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_string(name, false) || ZSTR_LEN(name) > 128 || !art_string(host, false) || !art_timeout(timeout)) {
        if (!EG(exception)) art_throw("Имя пула должно содержать от 1 до 128 байтов");
        return;
    }
    if (port < 1 || port > 65535 || (username && !art_string(username, true)) || (password && !art_string(password, true))) {
        if (!EG(exception)) art_throw("Порт должен быть от 1 до 65535");
        return;
    }
    object_init_ex(return_value, art_connection_ce); c = ART_OBJ(return_value);
    art_connection_init(c, timeout, options);
    if (EG(exception)) return;
    if (art_option_string(c, "webSocketPath")) { art_throw("Persistent-пул принимает только TCP/TLS; WebSocket содержит ресурсы запроса PHP"); return; }
    if (!art_pool_id(c, name, host, port, username, password, id)) return;
    if (art_pool_take(c, id) && art_pool_probe(return_value)) {
        if (ART_G(pool_hits) < ZEND_LONG_MAX) ART_G(pool_hits)++;
        return;
    }
    if (ART_G(pool_misses) < ZEND_LONG_MAX) ART_G(pool_misses)++;
    art_connection_open(c, host, port, username, password);
    if (!EG(exception)) {
        c->as.connection->persistent = true;
        memcpy(c->as.connection->pool_id, id, sizeof(id));
    }
}

/** Возвращает только очищенную аренду; прежний объект Connection становится закрытым. */
PHP_METHOD(Artemis_Connection, release)
{
    art_object *c = ART_OBJ(ZEND_THIS), *ignored;
    art_pool_entry *entry;
    pn_session_t *session;
    pn_link_t *link;
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (!art_require(c, &ignored)) return;
    if (!c->as.connection->persistent) { art_throw("release требует аренду Connection::persistent"); return; }
    if (c->as.connection->cbs_used) { art_disconnect(c); return; }
    if (c->as.connection->operations) { art_throw("Нельзя вернуть соединение с незавершёнными Operation"); return; }
    for (link = pn_link_head(c->as.connection->connection, 0); link; link = pn_link_next(link, 0)) {
        if (pn_link_get_context(link)) { art_throw("Перед release уничтожьте Sender, Receiver, Transaction и Delivery"); return; }
    }
    for (session = pn_session_head(c->as.connection->connection, 0); session; session = pn_session_next(session, 0)) {
        if (pn_session_get_context(session)) { art_throw("Перед release уничтожьте Session и её потомков"); return; }
    }
    art_pool_expire();
    if (ART_G(pool_count) >= 8) { art_disconnect(c); return; }
    entry = pemalloc(sizeof(*entry), 1);
    art_remote_snapshot(c);
    entry->native = *c->as.connection; entry->returned = (uint64_t) pn_proactor_now_64();
    entry->next = ART_G(pool); ART_G(pool) = entry; ART_G(pool_count)++;
    c->as.connection->connection = NULL; c->as.connection->proactor = NULL; c->as.connection->ssl_domain = NULL;
    c->as.connection->persistent = false; c->active = false;
    c->as.connection->observer = NULL;
}

/** Закрывает свободные соединения только текущего потока; действующие аренды сохраняются. */
PHP_METHOD(Artemis_Connection, clearPersistentPool)
{
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    art_pool_shutdown();
}

/** Возвращает счётчики без ключей, адресов и учётных данных. */
PHP_METHOD(Artemis_Connection, persistentPoolStats)
{
    ZEND_PARSE_PARAMETERS_NONE();
    art_pool_expire();
    array_init(return_value);
    add_assoc_long(return_value, "idle", (zend_long) ART_G(pool_count));
    add_assoc_long(return_value, "limit", 8);
    add_assoc_long(return_value, "hits", ART_G(pool_hits));
    add_assoc_long(return_value, "misses", ART_G(pool_misses));
}
