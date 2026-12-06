#ifndef ARTEMIS_CORE_H
#define ARTEMIS_CORE_H
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "../php_artemis.h"
#include "artemis_wire.h"
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244 4267)
#endif
#include "Zend/zend_exceptions.h"
#include "Zend/zend_interfaces.h"
#include "ext/standard/info.h"
#if PHP_VERSION_ID >= 80200
#include "Zend/zend_attributes.h"
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif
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
#include <proton/ssl.h>
#include <proton/terminus.h>
#include <proton/transport.h>
#include <proton/version.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

/* В Windows нужен стандартный C99 snprintf: форматтер PHP 7.4 не поддерживает все спецификаторы. */
#if defined(PHP_WIN32) && defined(snprintf)
#undef snprintf
#endif

#define ART_MAX_MESSAGE ((size_t) 16 * 1024 * 1024)

typedef struct art_websocket art_websocket;
typedef struct art_operation_state art_operation_state;
typedef struct art_object art_object;
typedef struct art_observer art_observer;
typedef struct art_remote_record art_remote_record;



typedef struct {
    pn_connection_t *connection;
    pn_proactor_t *proactor;
    pn_ssl_domain_t *ssl_domain;
    art_websocket *websocket;
    art_operation_state *operations;
    size_t operation_count;
    zend_long timeout;
    uint64_t sequence;
    bool used, remote_closed;
    size_t max_unsettled, max_message, max_properties, max_buffered;
    int prefetch;
    bool persistent;
    bool cbs_used;
    art_observer *observer;
    unsigned char pool_id[32];
} art_connection_state;

typedef struct {
    pn_session_t *session;
    pn_link_t *link;
    zend_string *address;
    zend_string *transaction_id;
    bool transaction_done;
    art_operation_state *operation;
    art_remote_record *remote;
    char *buffer;
    size_t length, capacity, unsettled;
} art_endpoint_state;

typedef struct {
    pn_delivery_t *delivery;
    bool settled, outgoing;
    uint64_t settlement;
    void *transaction;
} art_delivery_state;

enum { ART_REF_PARENT, ART_REF_ROOT, ART_REF_PAYLOAD, ART_REF_REMOTE, ART_REF_CAPTURE, ART_REF_COUNT };

/* Настоящий массив zval позволяет GC обходить ссылки без арифметики между членами структуры. */
struct art_object {
    zval refs[ART_REF_COUNT];
    bool active, failed;
    zend_string *error, *condition;
    zend_string *message_wire, *received_wire, *prepared_wire;
    bool native_dirty;
    size_t property_count;
    union {
        art_connection_state *connection;
        art_endpoint_state *endpoint;
        art_delivery_state *delivery;
        pn_message_t *message;
        art_operation_state *operation;
    } as;
    zend_object std;
};

#define ART_OBJ(zv) art_from_obj(Z_OBJ_P(zv))

typedef enum { ART_OPEN, ART_SESSION, ART_LINK, ART_SEND, ART_RECEIVE, ART_CLOSE, ART_POLL, ART_BATCH } art_wait_kind;

typedef struct {
    art_object *message;
    zval capture;
    pn_delivery_t *delivery;
    char *buffer;
    size_t capacity, length, offset;
    bool advanced, done, invalid, started;
    uint64_t outcome;
    zend_string *condition;
    char tag[32];
} art_batch_item;

typedef struct {
    art_wait_kind kind;
    art_object *object;
    pn_delivery_t *delivery;
    const char *bytes;
    size_t size;
    size_t offset;
    bool advanced;
    bool activity;
    art_batch_item *items;
    size_t count, next, completed, active, inflight_bytes;
    bool unknown;
    uint64_t expected;
    zend_string *transaction_id;
    zend_string *declared_id;
    art_object *capture;
    char tag[32];
} art_wait;

struct art_operation_state {
    art_object *owner;
    art_operation_state *next;
    art_wait wait;
    char *buffer;
    uint64_t started;
    zend_long timeout;
    bool complete, error, linked;
};

extern zend_class_entry *art_connection_ce, *art_session_ce, *art_sender_ce;
extern zend_class_entry *art_receiver_ce, *art_message_ce, *art_exception_ce, *art_timeout_ce;
extern zend_class_entry *art_connection_error_ce, *art_link_error_ce, *art_delivery_error_ce;
extern zend_class_entry *art_options_ce, *art_delivery_ce;
extern zend_class_entry *art_value_ce;
extern zend_class_entry *art_transaction_ce;
extern zend_class_entry *art_operation_ce;
extern zend_class_entry *art_management_ce;
PHP_METHOD(Artemis_Management, __construct);
PHP_METHOD(Artemis_Management, getCatalog);
PHP_METHOD(Artemis_Management, listResources);
PHP_METHOD(Artemis_Management, getAttributes);
PHP_METHOD(Artemis_Management, read);
PHP_METHOD(Artemis_Management, getMetricDefinitions);
PHP_METHOD(Artemis_Management, readMetrics);
extern zend_object_handlers art_handlers;

typedef struct art_pool_entry art_pool_entry;
ZEND_BEGIN_MODULE_GLOBALS(artemis)
    art_pool_entry *pool;
    zend_long pool_hits, pool_misses;
    uint64_t container_sequence;
    size_t pool_count;
ZEND_END_MODULE_GLOBALS(artemis)
ZEND_EXTERN_MODULE_GLOBALS(artemis)
#define ART_G(name) ZEND_MODULE_GLOBALS_ACCESSOR(artemis, name)
#if PHP_VERSION_ID >= 80000
#define ART_ARG_DEFAULT(name, type, value) ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, name, type, 0, value)
#else
#define ART_ARG_DEFAULT(name, type, value) ZEND_ARG_TYPE_INFO(0, name, type, 0)
#endif


art_object *art_from_obj(zend_object *object);
#define ART_OBJ(zv) art_from_obj(Z_OBJ_P(zv))

void art_throw(const char *text);
void art_raise(zend_class_entry *ce, const char *text, const char *phase,
    const char *condition, uint64_t outcome, bool unknown);
const char *art_error_text(art_object *o);
bool art_string(zend_string *s, bool empty);
bool art_timeout(zend_long timeout);
zend_object *art_create(zend_class_entry *ce);
void art_free(zend_object *object);
bool art_options_copy(zval *input, zval *output);
zval *art_option(art_object *c, const char *name);
zend_long art_option_long(art_object *c, const char *name, zend_long fallback);
bool art_option_bool(art_object *c, const char *name);
const char *art_option_string(art_object *c, const char *name);
zval *art_read(zend_class_entry *ce, zval *object, const char *name, zval *rv);
void art_write(zend_class_entry *ce, zval *object, const char *name, zval *value);
int art_hex(unsigned char byte);
bool art_atom_parse(zend_string *type, zend_string *value, pn_atom_t *atom);
bool art_atom_from_value(zval *object, pn_atom_t *atom);
bool art_atom_to_value(pn_atom_t atom, zval *output);
bool art_tls(art_object *c, pn_transport_t *transport, const char *host);
art_object *art_connection_of(art_object *object);
bool art_require(art_object *object, art_object **connection);
void art_condition(art_object *c, pn_condition_t *condition, const char *fallback);
int art_batch_progress(art_object *c, art_wait *w);
void art_settle_delivery(art_object *delivery, uint64_t outcome);
int art_progress(art_object *c, art_wait *w);
int art_pump(art_object *c, art_wait *w, zend_long timeout);
void art_network_event(art_object *c, art_wait *w, pn_event_t *event);
bool art_websocket_connect(art_object *c, const char *host, zend_long port, pn_transport_t *transport);
int art_websocket_pump(art_object *c, art_wait *w, zend_long timeout);
void art_websocket_free(art_object *c);
void art_websocket_finish(art_object *c);
bool art_websocket_security(art_object *c, zval *crypto);
void art_disconnect(art_object *c);
bool art_remote_init(art_object *c, pn_transport_t *transport);
void art_remote_destroy(art_observer *observer);
void art_remote_register(art_object *c, art_object *endpoint, const char *name);
void art_remote_forget(art_object *c, art_object *endpoint);
void art_remote_refresh(art_object *c);
void art_remote_snapshot(art_object *o);
void art_remote_delivery(art_object *receiver, pn_delivery_t *delivery, zval *output);
PHP_METHOD(Artemis_Endpoint, getRemoteInfo);
void art_connection_init(art_object *o, zend_long timeout, zval *options);
void art_connection_open(art_object *c, zend_string *host, zend_long port, zend_string *username, zend_string *password);
void art_session_create(zval *connection, zval *output);
void art_link_create(zval *session, zend_string *address, bool sender, zval *options, zval *output);
void art_invalidate_endpoints(art_object *c);
bool art_transaction_state(pn_delivery_t *delivery, zend_string *id, uint64_t outcome);
uint64_t art_transaction_outcome(pn_delivery_t *delivery, zend_string *id);
bool art_transaction_declared(pn_delivery_t *delivery, zend_string **id);
void art_transaction_abandon(art_object *o);
void art_create_link(INTERNAL_FUNCTION_PARAMETERS, bool sender);
void art_receive(INTERNAL_FUNCTION_PARAMETERS, bool manual);
void art_receive_result(zval *receiver, pn_delivery_t *delivery, bool manual, zval *output);
void art_operations_progress(art_object *c);
void art_operations_disconnect(art_object *c);
void art_operation_free(art_object *o);
void art_endpoint_operation_free(art_object *o);
void art_pool_shutdown(void);
void art_pool_clear(art_pool_entry **pool, size_t *count);
zend_long art_operations_timeout(art_object *c, zend_long timeout);
void art_delivery_finish(INTERNAL_FUNCTION_PARAMETERS, uint64_t outcome);
bool art_body(pn_message_t *message, zend_string *body);
bool art_typed_from_data(pn_data_t *data, zval *output, unsigned depth, size_t *nodes);
zend_string *art_value_encode(zval *node, size_t budget[2]);
bool art_value_decode(const char *bytes, size_t size, zval *output);
bool art_sections_decode(const char *bytes, size_t length, zval *output);
zend_string *art_sections_encode(zval *sections);
zval *art_typed_member(zval *node, const char *name);
bool art_typed_is(zval *node, const char *type);
bool art_message_native(art_object *message);
zend_string *art_message_current(art_object *message);
bool art_message_import(art_object *message, const char *bytes, size_t length, bool received);
bool art_message_encode(art_object *message, size_t limit, char **buffer, size_t *capacity, size_t *length);
bool art_message_patch(art_object *message, unsigned section, int field);
void art_message_snapshot(art_object *message, zval *output);
const char *const *art_message_field_names(unsigned id, size_t *count);
bool art_message_single_body(art_object *message);
bool art_message_cstring(art_object *message, int field);
bool art_message_legacy_size(zval *value);
PHP_METHOD(Artemis_Message, getSections);
PHP_METHOD(Artemis_Message, setSections);
PHP_METHOD(Artemis_Message, getSection);
PHP_METHOD(Artemis_Message, setSection);
PHP_METHOD(Artemis_Message, getHeaderFields);
PHP_METHOD(Artemis_Message, setHeaderFields);
PHP_METHOD(Artemis_Message, getPropertyFields);
PHP_METHOD(Artemis_Message, setPropertyFields);
PHP_METHOD(Artemis_Message, getReceivedEncoded);
PHP_METHOD(Artemis_Message, getPreparedEncoded);
void art_delivery_prepare(zval *sender, art_object *message, zval *output);
void art_delivery_record(art_object *delivery, pn_delivery_t *native, const char *phase, bool settled, bool unknown, uint64_t outcome);
void art_delivery_failed(art_object *delivery, bool unknown);
PHP_METHOD(Artemis_Delivery, getInfo);
PHP_METHOD(Artemis_Sender, getLastDelivery);
PHP_METHOD(Artemis_Operation, getDelivery);
PHP_METHOD(Artemis_Message, getDeliveryInfo);
int art_put_scalar(pn_data_t *data, zval *value);
bool art_get_scalar(pn_data_t *data, zval *value);
bool art_automatic_message(pn_message_t *message);
void art_set_field(INTERNAL_FUNCTION_PARAMETERS, int field);
void art_get_field(INTERNAL_FUNCTION_PARAMETERS, int field);
int art_put_node(pn_data_t *data, zval *value, unsigned depth, size_t *budget, bool map);
bool art_get_node(pn_data_t *data, zval *value, unsigned depth, size_t *budget);
void art_set_identifier(INTERNAL_FUNCTION_PARAMETERS, bool correlation);
void art_get_identifier(INTERNAL_FUNCTION_PARAMETERS, bool correlation);
bool art_encode(pn_message_t *message, size_t limit, char **buffer, size_t *capacity, size_t *length);
PHP_METHOD(Artemis_Connection, __construct);
PHP_METHOD(Artemis_Connection, putToken);
PHP_METHOD(Artemis_Connection, open);
PHP_METHOD(Artemis_Connection, connect);
PHP_METHOD(Artemis_Connection, persistent);
PHP_METHOD(Artemis_Connection, release);
PHP_METHOD(Artemis_Connection, clearPersistentPool);
PHP_METHOD(Artemis_Connection, persistentPoolStats);
PHP_METHOD(Artemis_Connection, close);
PHP_METHOD(Artemis_Connection, isOpen);
PHP_METHOD(Artemis_Connection, createSession);
PHP_METHOD(Artemis_Endpoint, __construct);
PHP_METHOD(Artemis_Endpoint, close);
PHP_METHOD(Artemis_Session, createSender);
PHP_METHOD(Artemis_Session, createReceiver);
PHP_METHOD(Artemis_Session, recreate);
PHP_METHOD(Artemis_Session, beginTransaction);
PHP_METHOD(Artemis_Transaction, send);
PHP_METHOD(Artemis_Transaction, accept);
PHP_METHOD(Artemis_Transaction, commit);
PHP_METHOD(Artemis_Transaction, rollback);
PHP_METHOD(Artemis_Transaction, isActive);
PHP_METHOD(Artemis_Sender, sendAsync);
PHP_METHOD(Artemis_Receiver, receiveAsync);
PHP_METHOD(Artemis_Operation, isComplete);
PHP_METHOD(Artemis_Operation, getResult);
PHP_METHOD(Artemis_Operation, cancel);
PHP_METHOD(Artemis_Sender, recreate);
PHP_METHOD(Artemis_Receiver, recreate);
PHP_METHOD(Artemis_Sender, send);
PHP_METHOD(Artemis_Receiver, receive);
PHP_METHOD(Artemis_Receiver, receiveDelivery);
PHP_METHOD(Artemis_ConnectionOptions, __construct);
PHP_METHOD(Artemis_Connection, poll);
PHP_METHOD(Artemis_Delivery, getMessage);
PHP_METHOD(Artemis_Delivery, accept);
PHP_METHOD(Artemis_Delivery, reject);
PHP_METHOD(Artemis_Delivery, release);
PHP_METHOD(Artemis_Sender, sendBatch);
PHP_METHOD(Artemis_Message, __construct);
PHP_METHOD(Artemis_Message, setBody);
PHP_METHOD(Artemis_Message, getBody);
PHP_METHOD(Artemis_Message, setProperties);
PHP_METHOD(Artemis_Message, getProperties);
PHP_METHOD(Artemis_Message, setHeaders);
PHP_METHOD(Artemis_Message, getHeaders);
PHP_METHOD(Artemis_Message, setSubject);
PHP_METHOD(Artemis_Message, getSubject);
PHP_METHOD(Artemis_Message, setContentType);
PHP_METHOD(Artemis_Message, getContentType);
PHP_METHOD(Artemis_Message, setMessageId);
PHP_METHOD(Artemis_Message, getMessageId);
PHP_METHOD(Artemis_Message, setCorrelationId);
PHP_METHOD(Artemis_Message, getCorrelationId);
PHP_METHOD(Artemis_AmqpValue, __construct);
PHP_METHOD(Artemis_AmqpValue, getType);
PHP_METHOD(Artemis_AmqpValue, getValue);
PHP_METHOD(Artemis_Message, setMessageIdValue);
PHP_METHOD(Artemis_Message, getMessageIdValue);
PHP_METHOD(Artemis_Message, setCorrelationIdValue);
PHP_METHOD(Artemis_Message, getCorrelationIdValue);
PHP_METHOD(Artemis_Message, setAddress);
PHP_METHOD(Artemis_Message, getAddress);
PHP_METHOD(Artemis_Message, setReplyTo);
PHP_METHOD(Artemis_Message, getReplyTo);
PHP_METHOD(Artemis_Message, setBodyValue);
PHP_METHOD(Artemis_Message, getBodyValue);
PHP_METHOD(Artemis_Message, toEncoded);
PHP_METHOD(Artemis_Message, fromEncoded);
PHP_METHOD(Artemis_Message, getDeliveryCount);
PHP_METHOD(Artemis_Message, isRedelivered);
PHP_METHOD(Artemis_Message, setAnnotations);
PHP_METHOD(Artemis_Message, getAnnotations);
#if PHP_VERSION_ID < 80000
HashTable *art_gc(zval *, zval **, int *);
#else
HashTable *art_gc(zend_object *, zval **, int *);
#endif
#endif
