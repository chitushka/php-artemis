#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "php_artemis.h"
#include "Zend/zend_exceptions.h"
#include "Zend/zend_interfaces.h"
#include "ext/standard/info.h"
#include <proton/codec.h>
#include <proton/condition.h>
#include <proton/connection.h>
#include <proton/delivery.h>
#include <proton/error.h>
#include <proton/event.h>
#include <proton/link.h>
#include <proton/message.h>
#include <proton/proactor.h>
#include <proton/sasl.h>
#include <proton/session.h>
#include <proton/terminus.h>
#include <proton/transport.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define ART_MAX_MESSAGE ((size_t) 16 * 1024 * 1024)

static zend_class_entry *art_connection_ce, *art_session_ce, *art_sender_ce;
static zend_class_entry *art_receiver_ce, *art_message_ce, *art_exception_ce, *art_timeout_ce;
static zend_object_handlers art_handlers;

/* Сильная ссылка на родителя сохраняет нативную иерархию до удаления потомков. */
typedef struct {
    pn_connection_t *connection;
    pn_proactor_t *proactor;
    pn_session_t *session;
    pn_link_t *link;
    pn_message_t *message;
    zval parent;
    zval root;
    zend_long timeout;
    uint64_t sequence;
    bool used;
    bool active;
    bool failed;
    char error[512];
    char *buffer;
    size_t length;
    size_t capacity;
    zend_object std;
} art_object;

static art_object *art_from_obj(zend_object *object)
{
    return (art_object *) ((char *) object - XtOffsetOf(art_object, std));
}

#define ART_OBJ(zv) art_from_obj(Z_OBJ_P(zv))

static void art_throw(const char *text)
{
    zend_throw_exception(art_exception_ce, text, 0);
}

static bool art_string(zend_string *s, bool empty)
{
    if ((!empty && ZSTR_LEN(s) == 0) || memchr(ZSTR_VAL(s), '\0', ZSTR_LEN(s)) != NULL) {
        art_throw("Строка пуста или содержит нулевой байт");
        return false;
    }
    return true;
}

static bool art_timeout(zend_long timeout)
{
    if (timeout < 1 || timeout > INT_MAX) {
        art_throw("Таймаут должен быть от 1 до 2147483647 миллисекунд");
        return false;
    }
    return true;
}

static art_object *art_connection_of(art_object *object)
{
    if (object->std.ce == art_connection_ce) {
        return object;
    }
    if (Z_ISUNDEF(object->parent)) {
        art_throw("Объект не инициализирован фабричным методом");
        return NULL;
    }
    if (object->std.ce == art_session_ce) {
        return ART_OBJ(&object->parent);
    }
    return art_connection_of(ART_OBJ(&object->parent));
}

static bool art_require(art_object *object, art_object **connection)
{
    art_object *c = art_connection_of(object);
    if (c == NULL) {
        return false;
    }
    if (!c->active || c->connection == NULL || c->failed || !object->active) {
        art_throw(c->failed && c->error[0] ? c->error : "Соединение или объект закрыт");
        return false;
    }
    if ((object->std.ce == art_sender_ce || object->std.ce == art_receiver_ce) &&
        !ART_OBJ(&object->parent)->active) {
        art_throw("Сессия закрыта");
        return false;
    }
    *connection = c;
    return true;
}

/* Ошибка сохраняется до освобождения события, содержащего текст Proton. */
static void art_condition(art_object *c, pn_condition_t *condition, const char *fallback)
{
    const char *name = pn_condition_get_name(condition);
    const char *description = pn_condition_get_description(condition);
    (void) snprintf(c->error, sizeof(c->error), "%s: %s", name ? name : fallback,
        description ? description : "Удалённый узел закрыл AMQP endpoint");
    c->failed = true;
}

typedef enum { ART_OPEN, ART_SESSION, ART_LINK, ART_SEND, ART_RECEIVE, ART_CLOSE } art_wait_kind;

typedef struct {
    art_wait_kind kind;
    art_object *object;
    pn_delivery_t *delivery;
    const char *bytes;
    size_t size;
    size_t offset;
    bool advanced;
    char tag[32];
} art_wait;

/* Чтение фрагментов освобождает окно сессии даже для сообщений в несколько кадров. */
static int art_progress(art_object *c, art_wait *w)
{
    art_object *o = w->object;
    if (w->kind == ART_CLOSE) {
        return c->connection == NULL || (pn_connection_state(c->connection) & PN_REMOTE_CLOSED);
    }
    if (c->connection == NULL || c->failed) {
        return -1;
    }
    if (w->kind == ART_OPEN) {
        return (pn_connection_state(c->connection) & PN_REMOTE_ACTIVE) != 0;
    }
    if (w->kind == ART_SESSION) {
        return (pn_session_state(o->session) & PN_REMOTE_ACTIVE) != 0;
    }
    if (w->kind == ART_LINK) {
        return (pn_link_state(o->link) & PN_REMOTE_ACTIVE) != 0;
    }
    if (w->kind == ART_SEND) {
        if (w->delivery == NULL) {
            if (pn_link_credit(o->link) <= 0) {
                return 0;
            }
            c->sequence++;
            (void) snprintf(w->tag, sizeof(w->tag), "%llu", (unsigned long long) c->sequence);
            w->delivery = pn_delivery(o->link, pn_dtag(w->tag, strlen(w->tag)));
            if (w->delivery == NULL) {
                art_throw("Не удалось создать отправку");
                return -1;
            }
        }
        if (!w->advanced) {
            ssize_t sent = pn_link_send(o->link, w->bytes + w->offset, w->size - w->offset);
            if (sent < 0) {
                art_throw("Ошибка передачи сообщения в Proton");
                return -1;
            }
            w->offset += (size_t) sent;
            if (w->offset == w->size) {
                if (!pn_link_advance(o->link)) {
                    art_throw("Не удалось завершить передачу сообщения");
                    return -1;
                }
                w->advanced = true;
            }
        }
        if (pn_delivery_remote_state(w->delivery) != 0 || pn_delivery_settled(w->delivery)) {
            if (pn_delivery_remote_state(w->delivery) != PN_ACCEPTED) {
                art_throw("Брокер не подтвердил сообщение состоянием ACCEPTED");
                return -1;
            }
            pn_delivery_settle(w->delivery);
            w->delivery = NULL;
            return 1;
        }
        return 0;
    }
    if (w->kind == ART_RECEIVE) {
        pn_delivery_t *delivery = pn_link_current(o->link);
        size_t pending;
        if (delivery == NULL || !pn_delivery_readable(delivery)) {
            return 0;
        }
        if (pn_delivery_aborted(delivery)) {
            pn_delivery_settle(delivery);
            o->length = 0;
            art_throw("Отправитель прервал передачу сообщения");
            return -1;
        }
        pending = pn_delivery_pending(delivery);
        if (pending > ART_MAX_MESSAGE - o->length) {
            art_throw("Сообщение превышает ограничение 16 МиБ");
            return -1;
        }
        if (pending > 0) {
            ssize_t received;
            size_t needed = o->length + pending;
            if (needed > o->capacity) {
                o->buffer = o->buffer ? erealloc(o->buffer, needed) : emalloc(needed);
                o->capacity = needed;
            }
            received = pn_link_recv(o->link, o->buffer + o->length, pending);
            if (received < 0) {
                art_throw("Ошибка чтения сообщения из Proton");
                return -1;
            }
            o->length += (size_t) received;
        }
        if (!pn_delivery_partial(delivery) && pn_delivery_pending(delivery) == 0) {
            w->delivery = delivery;
            return 1;
        }
    }
    return 0;
}

/* Один таймер ограничивает всё ожидание, включая кредит и частичную передачу. */
static int art_pump(art_object *c, art_wait *w, zend_long timeout)
{
    int result = 0;
    bool expired = false;
    pn_proactor_set_timeout(c->proactor, (pn_millis_t) timeout);
    if (c->connection != NULL) pn_connection_wake(c->connection);
    while (!expired) {
        pn_event_batch_t *batch;
        pn_event_t *event;
        result = art_progress(c, w);
        if (result != 0) {
            break;
        }
        batch = pn_proactor_wait(c->proactor);
        while ((event = pn_event_batch_next(batch)) != NULL) {
            pn_event_type_t type = pn_event_type(event);
            if (type == PN_PROACTOR_TIMEOUT) {
                expired = true;
            } else if (type == PN_TRANSPORT_ERROR) {
                art_condition(c, pn_transport_condition(pn_event_transport(event)), "Ошибка транспорта");
            } else if (type == PN_CONNECTION_REMOTE_CLOSE && w->kind != ART_CLOSE) {
                art_condition(c, pn_connection_remote_condition(c->connection), "Соединение закрыто");
                pn_connection_close(c->connection);
            } else if (type == PN_SESSION_REMOTE_CLOSE &&
                (pn_session_state(pn_event_session(event)) & PN_LOCAL_CLOSED) == 0) {
                art_condition(c, pn_session_remote_condition(pn_event_session(event)), "Сессия закрыта");
                pn_session_close(pn_event_session(event));
            } else if ((type == PN_LINK_REMOTE_CLOSE || type == PN_LINK_REMOTE_DETACH) &&
                (pn_link_state(pn_event_link(event)) & PN_LOCAL_CLOSED) == 0 &&
                (pn_session_state(pn_link_session(pn_event_link(event))) & PN_LOCAL_CLOSED) == 0 &&
                (pn_connection_state(c->connection) & PN_LOCAL_CLOSED) == 0) {
                art_condition(c, pn_link_remote_condition(pn_event_link(event)), "Канал закрыт");
                pn_link_close(pn_event_link(event));
            } else if (type == PN_TRANSPORT_CLOSED) {
                /* Proactor освободит всю иерархию после возврата пакета событий. */
                c->connection = NULL;
                if (w->kind != ART_CLOSE && !c->failed) {
                    c->failed = true;
                    (void) snprintf(c->error, sizeof(c->error), "Транспорт AMQP закрыт");
                }
            }
        }
        result = art_progress(c, w);
        pn_proactor_done(c->proactor, batch);
        if (result != 0) {
            break;
        }
    }
    pn_proactor_cancel_timeout(c->proactor);
    if (result < 0 && EG(exception) == NULL) {
        art_throw(c->error[0] ? c->error : "Ошибка AMQP");
    }
    return result;
}

static void art_disconnect(art_object *c)
{
    if (c->proactor != NULL) {
        pn_proactor_free(c->proactor);
        c->proactor = NULL;
        c->connection = NULL;
    }
    c->active = false;
}

static zend_object *art_create(zend_class_entry *ce)
{
    art_object *o = zend_object_alloc(sizeof(*o), ce);
    memset(o, 0, XtOffsetOf(art_object, std));
    ZVAL_UNDEF(&o->parent);
    ZVAL_UNDEF(&o->root);
    o->timeout = 5000;
    zend_object_std_init(&o->std, ce);
    object_properties_init(&o->std, ce);
    o->std.handlers = &art_handlers;
    if (ce == art_message_ce) {
        o->message = pn_message();
        if (o->message == NULL) {
            art_throw("Не удалось выделить сообщение Proton");
        }
    }
    return &o->std;
}

static void art_free(zend_object *object)
{
    art_object *o = art_from_obj(object);
    if (o->message != NULL) {
        pn_message_free(o->message);
    }
    if (object->ce == art_connection_ce) {
        art_disconnect(o);
    } else if (!Z_ISUNDEF(o->parent)) {
        art_object *parent = ART_OBJ(&o->parent);
        art_object *c = Z_ISUNDEF(o->root) ? parent : ART_OBJ(&o->root);
        if (c->connection != NULL) {
            if (o->link != NULL && parent->session != NULL) {
                pn_link_close(o->link);
                pn_link_free(o->link);
            } else if (o->session != NULL) {
                pn_session_close(o->session);
                pn_session_free(o->session);
            }
        }
        o->link = NULL;
        o->session = NULL;
        zval_ptr_dtor(&o->parent);
        ZVAL_UNDEF(&o->parent);
        if (!Z_ISUNDEF(o->root)) {
            zval_ptr_dtor(&o->root);
            ZVAL_UNDEF(&o->root);
        }
    }
    if (o->buffer != NULL) {
        efree(o->buffer);
    }
    zend_object_std_dtor(object);
}

/* Сигнатура get_gc изменилась в PHP 8; внутренний родитель виден сборщику циклов. */
#if PHP_VERSION_ID < 80000
static HashTable *art_gc(zval *zobject, zval **table, int *n)
{
    art_object *o = ART_OBJ(zobject);
    *table = &o->parent;
    *n = 2;
    return zend_std_get_properties(zobject);
}
#else
static HashTable *art_gc(zend_object *object, zval **table, int *n)
{
    art_object *o = art_from_obj(object);
    *table = &o->parent;
    *n = 2;
    return zend_std_get_properties(object);
}
#endif

#if PHP_VERSION_ID >= 80000
#define ART_ARG_DEFAULT(name, type, value) ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, name, type, 0, value)
#else
#define ART_ARG_DEFAULT(name, type, value) ZEND_ARG_TYPE_INFO(0, name, type, 0)
#endif

ZEND_BEGIN_ARG_INFO_EX(ai_connection, 0, 0, 0)
    ART_ARG_DEFAULT(timeoutMs, IS_LONG, "5000")
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_open, 0, 1, IS_VOID, 0)
    ZEND_ARG_TYPE_INFO(0, host, IS_STRING, 0)
    ART_ARG_DEFAULT(port, IS_LONG, "5672")
    ART_ARG_DEFAULT(username, IS_STRING, "\"\"")
    ART_ARG_DEFAULT(password, IS_STRING, "\"\"")
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_void, 0, 0, IS_VOID, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_bool, 0, 0, _IS_BOOL, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_session, 0, 0, Artemis\\Session, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_sender, 0, 1, Artemis\\Sender, 0)
    ZEND_ARG_TYPE_INFO(0, address, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_receiver, 0, 1, Artemis\\Receiver, 0)
    ZEND_ARG_TYPE_INFO(0, address, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_send, 0, 1, IS_VOID, 0)
    ZEND_ARG_OBJ_INFO(0, message, Artemis\\Message, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_receive, 0, 0, Artemis\\Message, 1)
#if PHP_VERSION_ID >= 80000
    ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeoutMs, IS_LONG, 1, "null")
#else
    ZEND_ARG_TYPE_INFO(0, timeoutMs, IS_LONG, 1)
#endif
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_INFO_EX(ai_body_ctor, 0, 0, 0)
    ART_ARG_DEFAULT(body, IS_STRING, "\"\"")
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_INFO_EX(ai_private, 0, 0, 0)
ZEND_END_ARG_INFO()

/** Создаёт настройки соединения; timeoutMs задаёт предел ожидания в миллисекундах. */
PHP_METHOD(Artemis_Connection, __construct)
{
    zend_long timeout = 5000;
    art_object *o = ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_START(0, 1)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(timeout)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_timeout(timeout)) {
        return;
    }
    if (o->used) {
        art_throw("Нельзя менять настройки использованного соединения");
        return;
    }
    o->timeout = timeout;
}

/** Открывает host:port, используя username/password для SASL PLAIN; возвращает void. */
PHP_METHOD(Artemis_Connection, open)
{
    zend_string *host, *username = NULL, *password = NULL;
    zend_long port = 5672;
    char address[PN_MAX_ADDR], port_string[16], container[80];
    pn_transport_t *transport;
    pn_sasl_t *sasl;
    art_object *c = ART_OBJ(ZEND_THIS);
    art_wait wait = {0};
    int length, result;
    ZEND_PARSE_PARAMETERS_START(1, 4)
        Z_PARAM_STR(host)
        Z_PARAM_OPTIONAL
        Z_PARAM_LONG(port)
        Z_PARAM_STR(username)
        Z_PARAM_STR(password)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_string(host, false) || (username && !art_string(username, true)) ||
        (password && !art_string(password, true))) {
        return;
    }
    if (port < 1 || port > 65535) {
        art_throw("Порт должен быть от 1 до 65535");
        return;
    }
    if (c->used) {
        art_throw("Соединение одноразовое: создайте новый объект Connection");
        return;
    }
    (void) snprintf(port_string, sizeof(port_string), "%ld", (long) port);
    length = pn_proactor_addr(address, sizeof(address), ZSTR_VAL(host), port_string);
    if (length < 0 || (size_t) length >= sizeof(address)) {
        art_throw("Слишком длинный адрес сервера");
        return;
    }
    c->used = true;
    c->proactor = pn_proactor();
    c->connection = pn_connection();
    transport = pn_transport();
    if (c->proactor == NULL || c->connection == NULL || transport == NULL) {
        if (transport) pn_transport_free(transport);
        if (c->connection) pn_connection_free(c->connection);
        c->connection = NULL;
        art_disconnect(c);
        art_throw("Не удалось выделить соединение Proton");
        return;
    }
    (void) snprintf(container, sizeof(container), "php-artemis-%p", (void *) c);
    pn_connection_set_container(c->connection, container);
    pn_connection_set_hostname(c->connection, ZSTR_VAL(host));
    sasl = pn_sasl(transport);
    if (sasl == NULL) {
        pn_transport_free(transport);
        pn_connection_free(c->connection);
        c->connection = NULL;
        art_disconnect(c);
        art_throw("SASL недоступен в сборке Proton");
        return;
    }
    if (username && ZSTR_LEN(username)) {
        pn_connection_set_user(c->connection, ZSTR_VAL(username));
        pn_connection_set_password(c->connection, password ? ZSTR_VAL(password) : "");
        pn_sasl_allowed_mechs(sasl, "PLAIN");
        pn_sasl_set_allow_insecure_mechs(sasl, true);
    } else {
        pn_sasl_allowed_mechs(sasl, "ANONYMOUS");
    }
    pn_transport_set_idle_timeout(transport, 30000);
    pn_connection_open(c->connection);
    pn_proactor_connect2(c->proactor, c->connection, transport, address);
    wait.kind = ART_OPEN;
    wait.object = c;
    result = art_pump(c, &wait, c->timeout);
    if (result <= 0) {
        art_disconnect(c);
        if (result == 0) zend_throw_exception(art_timeout_ce, "Истёк таймаут подключения", 0);
        return;
    }
    c->active = true;
}

/** Закрывает соединение и освобождает всю нативную иерархию; возвращает void. */
PHP_METHOD(Artemis_Connection, close)
{
    art_object *c = ART_OBJ(ZEND_THIS);
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (c->connection && c->active && !c->failed) {
        pn_connection_close(c->connection);
        wait.kind = ART_CLOSE;
        wait.object = c;
        (void) art_pump(c, &wait, c->timeout);
    }
    art_disconnect(c);
}

/** Возвращает локальное состояние соединения без сетевого ожидания. */
PHP_METHOD(Artemis_Connection, isOpen)
{
    art_object *c = ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_NONE();
    RETURN_BOOL(c->active && c->connection != NULL && !c->failed);
}

/** Создаёт нативную AMQP-сессию и возвращает объект Session. */
PHP_METHOD(Artemis_Connection, createSession)
{
    art_object *c, *s;
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_NONE();
    if (!art_require(ART_OBJ(ZEND_THIS), &c)) return;
    object_init_ex(return_value, art_session_ce);
    s = ART_OBJ(return_value);
    ZVAL_COPY(&s->parent, ZEND_THIS);
    s->session = pn_session(c->connection);
    if (!s->session) {
        art_throw("Не удалось выделить сессию Proton");
        return;
    }
    pn_session_open(s->session);
    s->active = true;
    wait.kind = ART_SESSION;
    wait.object = s;
    if (art_pump(c, &wait, c->timeout) == 0) {
        zend_throw_exception(art_timeout_ce, "Истёк таймаут открытия сессии", 0);
    }
}

/** Запрещает создание endpoint без фабрики Connection/Session. */
PHP_METHOD(Artemis_Endpoint, __construct)
{
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    art_throw("Используйте фабричный метод Connection или Session");
}

/** Закрывает сессию либо канал; повторное закрытие допустимо, результат void. */
PHP_METHOD(Artemis_Endpoint, close)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    ZEND_PARSE_PARAMETERS_NONE();
    (void) return_value;
    if (!o->active) return;
    c = art_connection_of(o);
    if (!c) return;
    if (c->connection != NULL) {
        if (o->link) pn_link_close(o->link);
        else if (o->session) pn_session_close(o->session);
    }
    o->active = false;
}

static void art_create_link(INTERNAL_FUNCTION_PARAMETERS, bool sender)
{
    zend_string *address;
    art_object *s = ART_OBJ(ZEND_THIS), *c, *link;
    char name[80];
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_STR(address)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_string(address, false) || !art_require(s, &c)) return;
    object_init_ex(return_value, sender ? art_sender_ce : art_receiver_ce);
    link = ART_OBJ(return_value);
    ZVAL_COPY(&link->parent, ZEND_THIS);
    ZVAL_COPY(&link->root, &s->parent);
    c->sequence++;
    (void) snprintf(name, sizeof(name), "php-%s-%llu", sender ? "sender" : "receiver",
        (unsigned long long) c->sequence);
    link->link = sender ? pn_sender(s->session, name) : pn_receiver(s->session, name);
    if (!link->link) {
        art_throw("Не удалось выделить канал Proton");
        return;
    }
    if (pn_terminus_set_address(sender ? pn_link_target(link->link) : pn_link_source(link->link),
        ZSTR_VAL(address)) != 0) {
        art_throw("Не удалось задать адрес канала");
        return;
    }
    pn_link_set_snd_settle_mode(link->link, PN_SND_UNSETTLED);
    pn_link_set_rcv_settle_mode(link->link, PN_RCV_FIRST);
    pn_link_open(link->link);
    link->active = true;
    wait.kind = ART_LINK;
    wait.object = link;
    if (art_pump(c, &wait, c->timeout) == 0) {
        zend_throw_exception(art_timeout_ce, "Истёк таймаут открытия канала", 0);
    }
}

/** Создаёт отправителя на address и возвращает Sender. */
PHP_METHOD(Artemis_Session, createSender)
{
    art_create_link(INTERNAL_FUNCTION_PARAM_PASSTHRU, true);
}

/** Создаёт получателя на address и возвращает Receiver. */
PHP_METHOD(Artemis_Session, createReceiver)
{
    art_create_link(INTERNAL_FUNCTION_PARAM_PASSTHRU, false);
}

/** Передаёт Message и ждёт ACCEPTED от брокера; возвращает void. */
PHP_METHOD(Artemis_Sender, send)
{
    zval *message;
    art_object *o = ART_OBJ(ZEND_THIS), *c;
    size_t capacity = 1024, size = capacity;
    char *bytes;
    int code, result;
    art_wait wait = {0};
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_OBJECT_OF_CLASS(message, art_message_ce)
    ZEND_PARSE_PARAMETERS_END();
    (void) return_value;
    if (!art_require(o, &c)) return;
    bytes = emalloc(size);
    while ((code = pn_message_encode(ART_OBJ(message)->message, bytes, &size)) == PN_OVERFLOW) {
        if (capacity >= ART_MAX_MESSAGE) {
            efree(bytes);
            art_throw("Закодированное сообщение превышает 16 МиБ");
            return;
        }
        capacity *= 2;
        size = capacity;
        bytes = erealloc(bytes, capacity);
    }
    if (code != 0) {
        efree(bytes);
        art_throw("Не удалось закодировать сообщение AMQP");
        return;
    }
    wait.kind = ART_SEND;
    wait.object = o;
    wait.bytes = bytes;
    wait.size = size;
    result = art_pump(c, &wait, c->timeout);
    efree(bytes);
    if (result <= 0) {
        /* После неопределённого исхода отправки соединение нельзя использовать повторно. */
        art_disconnect(c);
        if (result == 0) zend_throw_exception(art_timeout_ce, "Истёк таймаут отправки; результат доставки неизвестен", 0);
    }
}

/** Возвращает Message либо null по истечении timeoutMs; подтверждает только декодированные сообщения. */
PHP_METHOD(Artemis_Receiver, receive)
{
    art_object *o = ART_OBJ(ZEND_THIS), *c, *message;
    zend_long timeout = 0;
    zend_bool timeout_is_null = 1;
    int result;
    art_wait wait = {0};
    if (zend_parse_parameters(ZEND_NUM_ARGS(), "|l!", &timeout, &timeout_is_null) == FAILURE) return;
    if (!art_require(o, &c)) return;
    if (timeout_is_null) timeout = c->timeout;
    if (!art_timeout(timeout)) return;
    if (pn_link_credit(o->link) <= 0 && pn_link_current(o->link) == NULL) {
        pn_link_flow(o->link, 1);
    }
    wait.kind = ART_RECEIVE;
    wait.object = o;
    result = art_pump(c, &wait, timeout);
    if (result == 0) RETURN_NULL();
    if (result < 0) {
        art_disconnect(c);
        return;
    }
    object_init_ex(return_value, art_message_ce);
    message = ART_OBJ(return_value);
    if (message->message == NULL) return;
    if (pn_message_decode(message->message, o->buffer ? o->buffer : "", o->length) != 0) {
        pn_delivery_update(wait.delivery, PN_REJECTED);
        pn_delivery_settle(wait.delivery);
        o->length = 0;
        art_throw("Получено некорректное сообщение AMQP");
        return;
    }
    pn_delivery_update(wait.delivery, PN_ACCEPTED);
    pn_delivery_settle(wait.delivery);
    o->length = 0;
}

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_set_body, 0, 1, Artemis\\Message, 0)
    ZEND_ARG_TYPE_INFO(0, body, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_get_body, 0, 0, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_set_array, 0, 1, Artemis\\Message, 0)
    ZEND_ARG_TYPE_INFO(0, values, IS_ARRAY, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_get_array, 0, 0, IS_ARRAY, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_set_string, 0, 1, Artemis\\Message, 0)
    ZEND_ARG_TYPE_INFO(0, value, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_nullable_string, 0, 0, IS_STRING, 1)
ZEND_END_ARG_INFO()

static bool art_body(pn_message_t *message, zend_string *body)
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
    if (body) (void) art_body(ART_OBJ(ZEND_THIS)->message, body);
}

/** Заменяет бинарное тело body; возвращает текущее сообщение. */
PHP_METHOD(Artemis_Message, setBody)
{
    zend_string *body;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_STR(body)
    ZEND_PARSE_PARAMETERS_END();
    if (art_body(ART_OBJ(ZEND_THIS)->message, body)) RETURN_ZVAL(ZEND_THIS, 1, 0);
}

/** Возвращает тело AMQP DATA либо строковое AMQP VALUE без изменения байтов. */
PHP_METHOD(Artemis_Message, getBody)
{
    pn_data_t *data = pn_message_body(ART_OBJ(ZEND_THIS)->message);
    pn_bytes_t bytes;
    ZEND_PARSE_PARAMETERS_NONE();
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

static int art_put_scalar(pn_data_t *data, zval *value)
{
    ZVAL_DEREF(value);
    switch (Z_TYPE_P(value)) {
        case IS_NULL: return pn_data_put_null(data);
        case IS_TRUE: return pn_data_put_bool(data, true);
        case IS_FALSE: return pn_data_put_bool(data, false);
        case IS_LONG: return pn_data_put_long(data, (int64_t) Z_LVAL_P(value));
        case IS_DOUBLE: return pn_data_put_double(data, Z_DVAL_P(value));
        case IS_STRING: return pn_data_put_string(data, pn_bytes(Z_STRLEN_P(value), Z_STRVAL_P(value)));
        default: return PN_ARG_ERR;
    }
}

/** Заменяет application-properties массивом строковых ключей и скалярных значений; возвращает Message. */
PHP_METHOD(Artemis_Message, setProperties)
{
    zval *values, *value;
    zend_string *key;
    pn_data_t *temporary;
    int code = 0;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ARRAY(values)
    ZEND_PARSE_PARAMETERS_END();
    temporary = pn_data(0);
    if (!temporary) {
        art_throw("Не удалось выделить свойства сообщения");
        return;
    }
    code = pn_data_put_map(temporary);
    if (code == 0 && !pn_data_enter(temporary)) code = PN_ERR;
    ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(values), key, value) {
        if (code != 0) break;
        if (key == NULL || ZSTR_LEN(key) == 0 || memchr(ZSTR_VAL(key), '\0', ZSTR_LEN(key))) {
            code = PN_ARG_ERR;
            break;
        }
        code = pn_data_put_string(temporary, pn_bytes(ZSTR_LEN(key), ZSTR_VAL(key)));
        if (code == 0) code = art_put_scalar(temporary, value);
    } ZEND_HASH_FOREACH_END();
    if (code == 0 && !pn_data_exit(temporary)) code = PN_ERR;
    if (code == 0) code = pn_data_copy(pn_message_properties(ART_OBJ(ZEND_THIS)->message), temporary);
    pn_data_free(temporary);
    if (code != 0) {
        art_throw("Свойства должны иметь непустые строковые ключи и значения string/int/float/bool/null");
        return;
    }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}

static bool art_get_scalar(pn_data_t *data, zval *value)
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
            if (unsigned_value > (uint64_t) ZEND_LONG_MAX) return false;
            ZVAL_LONG(value, (zend_long) unsigned_value);
            return true;
        case PN_FLOAT: ZVAL_DOUBLE(value, pn_data_get_float(data)); return true;
        case PN_DOUBLE: ZVAL_DOUBLE(value, pn_data_get_double(data)); return true;
        case PN_STRING: bytes = pn_data_get_string(data); goto string_value;
        case PN_BINARY: bytes = pn_data_get_binary(data); goto string_value;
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

/** Возвращает application-properties в виде массива, сохраняя типы скаляров. */
PHP_METHOD(Artemis_Message, getProperties)
{
    pn_data_t *data = pn_message_properties(ART_OBJ(ZEND_THIS)->message);
    ZEND_PARSE_PARAMETERS_NONE();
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
    zval *values, *value;
    zend_string *key;
    pn_message_t *message = ART_OBJ(ZEND_THIS)->message;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_ARRAY(values)
    ZEND_PARSE_PARAMETERS_END();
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
    } ZEND_HASH_FOREACH_END();
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}

/** Возвращает durable, priority и ttl сообщения в виде массива. */
PHP_METHOD(Artemis_Message, getHeaders)
{
    pn_message_t *message = ART_OBJ(ZEND_THIS)->message;
    ZEND_PARSE_PARAMETERS_NONE();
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

static void art_set_field(INTERNAL_FUNCTION_PARAMETERS, int field)
{
    zend_string *value;
    pn_message_t *message = ART_OBJ(ZEND_THIS)->message;
    pn_atom_t atom;
    int code;
    ZEND_PARSE_PARAMETERS_START(1, 1)
        Z_PARAM_STR(value)
    ZEND_PARSE_PARAMETERS_END();
    if (!art_string(value, true)) return;
    memset(&atom, 0, sizeof(atom));
    atom.type = PN_STRING;
    atom.u.as_bytes = pn_bytes(ZSTR_LEN(value), ZSTR_VAL(value));
    if (field == 0) code = pn_message_set_subject(message, ZSTR_VAL(value));
    else if (field == 1) code = pn_message_set_content_type(message, ZSTR_VAL(value));
    else if (field == 2) code = pn_message_set_id(message, atom);
    else code = pn_message_set_correlation_id(message, atom);
    if (code != 0) {
        art_throw("Не удалось задать стандартное свойство сообщения");
        return;
    }
    RETURN_ZVAL(ZEND_THIS, 1, 0);
}

static void art_get_field(INTERNAL_FUNCTION_PARAMETERS, int field)
{
    pn_message_t *message = ART_OBJ(ZEND_THIS)->message;
    pn_atom_t atom;
    const char *text;
    ZEND_PARSE_PARAMETERS_NONE();
    if (field < 2) {
        text = field == 0 ? pn_message_get_subject(message) : pn_message_get_content_type(message);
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

static const zend_function_entry art_connection_methods[] = {
    PHP_ME(Artemis_Connection, __construct, ai_connection, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, open, ai_open, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, isOpen, ai_bool, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, createSession, ai_session, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_session_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Session, createSender, ai_sender, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Session, createReceiver, ai_receiver, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_sender_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Sender, send, ai_send, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_receiver_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Receiver, receive, ai_receive, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_message_methods[] = {
    PHP_ME(Artemis_Message, __construct, ai_body_ctor, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setBody, ai_set_body, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getBody, ai_get_body, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setProperties, ai_set_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getProperties, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setHeaders, ai_set_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getHeaders, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setSubject, ai_set_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getSubject, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setContentType, ai_set_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getContentType, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setMessageId, ai_set_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getMessageId, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setCorrelationId, ai_set_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getCorrelationId, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static zend_class_entry *art_register(const char *name, size_t length, const zend_function_entry *methods)
{
    zend_class_entry entry, *ce;
    INIT_CLASS_ENTRY_EX(entry, name, length, methods);
    ce = zend_register_internal_class(&entry);
    ce->create_object = art_create;
    ce->ce_flags |= ZEND_ACC_FINAL;
#if PHP_VERSION_ID >= 80100
    ce->ce_flags |= ZEND_ACC_NOT_SERIALIZABLE;
#else
    ce->serialize = zend_class_serialize_deny;
    ce->unserialize = zend_class_unserialize_deny;
#endif
#if PHP_VERSION_ID >= 80200
    ce->ce_flags |= ZEND_ACC_NO_DYNAMIC_PROPERTIES;
#endif
    return ce;
}

#define ART_REGISTER(name, methods) art_register(name, sizeof(name) - 1, methods)

PHP_MINIT_FUNCTION(artemis)
{
    zend_class_entry entry;
    (void) type;
    (void) module_number;
    memcpy(&art_handlers, zend_get_std_object_handlers(), sizeof(art_handlers));
    art_handlers.offset = XtOffsetOf(art_object, std);
    art_handlers.free_obj = art_free;
    art_handlers.clone_obj = NULL;
    art_handlers.get_gc = art_gc;
    INIT_CLASS_ENTRY(entry, "Artemis\\Exception", NULL);
    art_exception_ce = zend_register_internal_class_ex(&entry, zend_ce_exception);
    INIT_CLASS_ENTRY(entry, "Artemis\\TimeoutException", NULL);
    art_timeout_ce = zend_register_internal_class_ex(&entry, art_exception_ce);
    art_connection_ce = ART_REGISTER("Artemis\\Connection", art_connection_methods);
    art_session_ce = ART_REGISTER("Artemis\\Session", art_session_methods);
    art_sender_ce = ART_REGISTER("Artemis\\Sender", art_sender_methods);
    art_receiver_ce = ART_REGISTER("Artemis\\Receiver", art_receiver_methods);
    art_message_ce = ART_REGISTER("Artemis\\Message", art_message_methods);
    return SUCCESS;
}

PHP_MINFO_FUNCTION(artemis)
{
    (void) zend_module;
    php_info_print_table_start();
    php_info_print_table_row(2, "artemis", "enabled");
    php_info_print_table_row(2, "Version", PHP_ARTEMIS_VERSION);
    php_info_print_table_row(2, "Protocol", "AMQP 1.0 / Qpid Proton C proactor");
    php_info_print_table_end();
}

PHP_RINIT_FUNCTION(artemis)
{
    (void) type;
    (void) module_number;
#if defined(ZTS) && defined(COMPILE_DL_ARTEMIS)
    ZEND_TSRMLS_CACHE_UPDATE();
#endif
    return SUCCESS;
}

zend_module_entry artemis_module_entry = {
    STANDARD_MODULE_HEADER,
    "artemis",
    NULL,
    PHP_MINIT(artemis),
    NULL,
    PHP_RINIT(artemis),
    NULL,
    PHP_MINFO(artemis),
    PHP_ARTEMIS_VERSION,
    STANDARD_MODULE_PROPERTIES
};

#ifdef COMPILE_DL_ARTEMIS
#ifdef ZTS
ZEND_TSRMLS_CACHE_DEFINE()
#endif
ZEND_GET_MODULE(artemis)
#endif
