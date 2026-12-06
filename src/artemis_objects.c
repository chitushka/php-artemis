#include "artemis_core.h"

art_object *art_from_obj(zend_object *object)
{
    return (art_object *) ((char *) object - XtOffsetOf(art_object, std));
}

#define ART_OBJ(zv) art_from_obj(Z_OBJ_P(zv))

void art_throw(const char *text)
{
    zend_throw_exception(art_exception_ce, text, 0);
}

/* Публичные свойства исключений сохраняют контекст без разбора текста приложением. */
void art_raise(zend_class_entry *ce, const char *text, const char *phase,
    const char *condition, uint64_t outcome, bool unknown)
{
    zend_object *exception = zend_throw_exception(ce, text, 0);
#if PHP_VERSION_ID < 80000
    zval wrapper;
    ZVAL_OBJ(&wrapper, exception);
#define ART_EXCEPTION &wrapper
#else
#define ART_EXCEPTION exception
#endif
    zend_update_property_string(art_exception_ce, ART_EXCEPTION, "phase", sizeof("phase") - 1, phase);
    if (condition) zend_update_property_string(art_exception_ce, ART_EXCEPTION, "conditionName", sizeof("conditionName") - 1, condition);
    zend_update_property_string(art_exception_ce, ART_EXCEPTION, "remoteDescription", sizeof("remoteDescription") - 1, text);
    zend_update_property_long(art_exception_ce, ART_EXCEPTION, "outcome", sizeof("outcome") - 1, (zend_long) outcome);
    zend_update_property_bool(art_exception_ce, ART_EXCEPTION, "outcomeUnknown", sizeof("outcomeUnknown") - 1, unknown);
#undef ART_EXCEPTION
}

const char *art_error_text(art_object *o)
{
    return o->error ? ZSTR_VAL(o->error) : "Соединение или объект закрыт";
}

bool art_string(zend_string *s, bool empty)
{
    if ((!empty && ZSTR_LEN(s) == 0) || memchr(ZSTR_VAL(s), '\0', ZSTR_LEN(s)) != NULL) {
        art_throw("Строка пуста или содержит нулевой байт");
        return false;
    }
    return true;
}

bool art_timeout(zend_long timeout)
{
    if (timeout < 1 || timeout > INT_MAX) {
        art_throw("Таймаут должен быть от 1 до 2147483647 миллисекунд");
        return false;
    }
    return true;
}


zend_object *art_create(zend_class_entry *ce)
{
    unsigned i;
    art_object *o = zend_object_alloc(sizeof(*o), ce);
    memset(o, 0, XtOffsetOf(art_object, std));
    for (i = 0; i < ART_REF_COUNT; i++) ZVAL_UNDEF(&o->refs[i]);
    zend_object_std_init(&o->std, ce);
    object_properties_init(&o->std, ce);
    o->std.handlers = &art_handlers;
    if (ce == art_connection_ce) {
        o->as.connection = ecalloc(1, sizeof(*o->as.connection));
        o->as.connection->timeout = 5000;
        o->as.connection->max_message = ART_MAX_MESSAGE;
        o->as.connection->max_properties = 1024;
        o->as.connection->max_unsettled = 128;
        o->as.connection->max_buffered = 33554432;
        o->as.connection->prefetch = 1;
    } else if (ce == art_message_ce) {
        o->as.message = pn_message();
        if (!o->as.message) art_throw("Не удалось выделить сообщение Proton");
    } else if (ce == art_delivery_ce) {
        o->as.delivery = ecalloc(1, sizeof(*o->as.delivery));
    } else if (ce == art_operation_ce) {
        o->as.operation = ecalloc(1, sizeof(*o->as.operation));
    } else if (ce != art_management_ce) {
        o->as.endpoint = ecalloc(1, sizeof(*o->as.endpoint));
    }
    return &o->std;
}

void art_free(zend_object *object)
{
    art_object *o = art_from_obj(object);
    bool endpoint = object->ce == art_session_ce || object->ce == art_sender_ce || object->ce == art_receiver_ce || object->ce == art_transaction_ce;
    if (endpoint && o->as.endpoint->operation) art_endpoint_operation_free(o);
    if (object->ce == art_transaction_ce) art_transaction_abandon(o);
    o->active = false;
    if (object->ce == art_message_ce) {
        if (o->as.message) pn_message_free(o->as.message);
        o->as.message = NULL;
    } else if (object->ce == art_connection_ce) {
        art_disconnect(o);
    } else if (object->ce == art_operation_ce) {
        art_operation_free(o);
    } else if (object->ce == art_delivery_ce && !Z_ISUNDEF(o->refs[ART_REF_PARENT])) {
        if (!o->as.delivery->settled) art_settle_delivery(o, PN_RELEASED);
    } else if (endpoint && !Z_ISUNDEF(o->refs[ART_REF_PARENT])) {
        art_object *parent = ART_OBJ(&o->refs[ART_REF_PARENT]);
        art_object *c = Z_ISUNDEF(o->refs[ART_REF_ROOT]) ? parent : ART_OBJ(&o->refs[ART_REF_ROOT]);
        if (c->active && c->as.connection && c->as.connection->connection) {
            if (o->as.endpoint->link && parent->as.endpoint && parent->as.endpoint->session) {
                pn_link_set_context(o->as.endpoint->link, NULL);
                pn_link_close(o->as.endpoint->link);
                pn_link_free(o->as.endpoint->link);
            } else if (o->as.endpoint->session) {
                pn_link_t *link;
                for (link = pn_link_head(c->as.connection->connection, 0); link; link = pn_link_next(link, 0)) {
                    if (pn_link_session(link) == o->as.endpoint->session) pn_link_set_context(link, NULL);
                }
                pn_session_set_context(o->as.endpoint->session, NULL);
                pn_session_close(o->as.endpoint->session);
                pn_session_free(o->as.endpoint->session);
            }
        }
    }
    if (endpoint) {
        art_object *c = !Z_ISUNDEF(o->refs[ART_REF_ROOT]) ? ART_OBJ(&o->refs[ART_REF_ROOT]) :
            !Z_ISUNDEF(o->refs[ART_REF_PARENT]) ? ART_OBJ(&o->refs[ART_REF_PARENT]) : NULL;
        if (c && c->std.ce == art_connection_ce) art_remote_forget(c, o);
        if (o->as.endpoint->buffer) efree(o->as.endpoint->buffer);
        if (o->as.endpoint->address) zend_string_release(o->as.endpoint->address);
        if (o->as.endpoint->transaction_id) zend_string_release(o->as.endpoint->transaction_id);
        efree(o->as.endpoint); o->as.endpoint = NULL;
    } else if (object->ce == art_connection_ce) {
        efree(o->as.connection); o->as.connection = NULL;
    } else if (object->ce == art_delivery_ce) {
        efree(o->as.delivery); o->as.delivery = NULL;
    }
    if (!Z_ISUNDEF(o->refs[ART_REF_PARENT])) zval_ptr_dtor(&o->refs[ART_REF_PARENT]);
    ZVAL_UNDEF(&o->refs[ART_REF_PARENT]);
    if (!Z_ISUNDEF(o->refs[ART_REF_ROOT])) zval_ptr_dtor(&o->refs[ART_REF_ROOT]);
    ZVAL_UNDEF(&o->refs[ART_REF_ROOT]);
    if (!Z_ISUNDEF(o->refs[ART_REF_PAYLOAD])) zval_ptr_dtor(&o->refs[ART_REF_PAYLOAD]);
    ZVAL_UNDEF(&o->refs[ART_REF_PAYLOAD]);
    if (!Z_ISUNDEF(o->refs[ART_REF_REMOTE])) zval_ptr_dtor(&o->refs[ART_REF_REMOTE]);
    if (!Z_ISUNDEF(o->refs[ART_REF_CAPTURE])) zval_ptr_dtor(&o->refs[ART_REF_CAPTURE]);
    if (o->error) zend_string_release(o->error);
    if (o->condition) zend_string_release(o->condition);
    if (o->message_wire) zend_string_release(o->message_wire);
    if (o->received_wire) zend_string_release(o->received_wire);
    if (o->prepared_wire) zend_string_release(o->prepared_wire);
    zend_object_std_dtor(object);
}
/* Сигнатура get_gc изменилась в PHP 8; внутренний родитель виден сборщику циклов. */
#if PHP_VERSION_ID < 80000
HashTable *art_gc(zval *zobject, zval **table, int *n)
{
    art_object *o = ART_OBJ(zobject);
    *table = &o->refs[ART_REF_PARENT];
    *n = ART_REF_COUNT;
    return zend_std_get_properties(zobject);
}
#else
HashTable *art_gc(zend_object *object, zval **table, int *n)
{
    art_object *o = art_from_obj(object);
    *table = &o->refs[ART_REF_PARENT];
    *n = ART_REF_COUNT;
    return zend_std_get_properties(object);
}
#endif
