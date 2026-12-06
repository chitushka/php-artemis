#include "src/artemis_core.h"
#include "src/artemis_arginfo.h"

zend_class_entry *art_connection_ce, *art_session_ce, *art_sender_ce;
zend_class_entry *art_receiver_ce, *art_message_ce, *art_exception_ce, *art_timeout_ce;
zend_class_entry *art_connection_error_ce, *art_link_error_ce, *art_delivery_error_ce;
zend_class_entry *art_options_ce, *art_delivery_ce;
zend_class_entry *art_value_ce;
zend_class_entry *art_transaction_ce;
zend_class_entry *art_operation_ce;
zend_class_entry *art_management_ce;
zend_object_handlers art_handlers;
ZEND_DECLARE_MODULE_GLOBALS(artemis)


static const zend_function_entry art_connection_methods[] = {
    PHP_ME(Artemis_Connection, __construct, ai_connection, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, open, ai_open, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, connect, ai_connect, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
    PHP_ME(Artemis_Connection, persistent, ai_persistent, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
    PHP_ME(Artemis_Connection, release, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, clearPersistentPool, ai_void, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
    PHP_ME(Artemis_Connection, persistentPoolStats, ai_get_array, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
    PHP_ME(Artemis_Connection, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, isOpen, ai_bool, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, createSession, ai_session, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, poll, ai_poll, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Connection, putToken, ai_put_token, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, getRemoteInfo, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_session_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Session, createSender, ai_sender, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Session, createReceiver, ai_receiver, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Session, recreate, ai_recreate_session, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Session, beginTransaction, ai_transaction, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, getRemoteInfo, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_sender_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Sender, send, ai_send, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Sender, sendBatch, ai_batch, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Sender, sendAsync, ai_send_async, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Sender, getLastDelivery, ai_last_delivery, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Sender, recreate, ai_recreate_sender, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, getRemoteInfo, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_receiver_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Receiver, receive, ai_receive, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Receiver, receiveDelivery, ai_delivery, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Receiver, receiveAsync, ai_receive_async, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Receiver, recreate, ai_recreate_receiver, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, getRemoteInfo, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Endpoint, close, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_options_methods[] = {
    PHP_ME(Artemis_ConnectionOptions, __construct, ai_options, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_transaction_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Transaction, send, ai_transaction_send, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Transaction, accept, ai_transaction_accept, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Transaction, commit, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Transaction, rollback, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Transaction, isActive, ai_bool, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_operation_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Operation, isComplete, ai_bool, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Operation, getResult, ai_get_node, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Operation, getDelivery, ai_last_delivery, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Operation, cancel, ai_void, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_management_methods[] = {
    PHP_ME(Artemis_Management, __construct, ai_management, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Management, getCatalog, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Management, listResources, ai_management_list, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Management, getAttributes, ai_management_resource, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Management, read, ai_management_read, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Management, getMetricDefinitions, ai_management_resource, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Management, readMetrics, ai_management_resource, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_value_methods[] = {
    PHP_ME(Artemis_AmqpValue, __construct, ai_atom_ctor, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_AmqpValue, getType, ai_get_body, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_AmqpValue, getValue, ai_get_body, ZEND_ACC_PUBLIC)
    PHP_FE_END
};

static const zend_function_entry art_delivery_methods[] = {
    PHP_ME(Artemis_Endpoint, __construct, ai_private, ZEND_ACC_PRIVATE)
    PHP_ME(Artemis_Delivery, getMessage, ai_delivery_message, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Delivery, getInfo, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Delivery, accept, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Delivery, reject, ai_void, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Delivery, release, ai_void, ZEND_ACC_PUBLIC)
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
    PHP_ME(Artemis_Message, setMessageIdValue, ai_set_atom, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getMessageIdValue, ai_get_atom, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setCorrelationIdValue, ai_set_atom, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getCorrelationIdValue, ai_get_atom, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setAddress, ai_set_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getAddress, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setReplyTo, ai_set_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getReplyTo, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setBodyValue, ai_set_node, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getBodyValue, ai_get_node, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, toEncoded, ai_get_body, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, fromEncoded, ai_decode, ZEND_ACC_PUBLIC | ZEND_ACC_STATIC)
    PHP_ME(Artemis_Message, getDeliveryCount, ai_long, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, isRedelivered, ai_bool, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setAnnotations, ai_set_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getAnnotations, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getSections, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setSections, ai_set_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getSection, ai_section_get, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setSection, ai_section_set, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getHeaderFields, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setHeaderFields, ai_set_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getPropertyFields, ai_get_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, setPropertyFields, ai_set_array, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getReceivedEncoded, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getPreparedEncoded, ai_nullable_string, ZEND_ACC_PUBLIC)
    PHP_ME(Artemis_Message, getDeliveryInfo, ai_get_array, ZEND_ACC_PUBLIC)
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

#if PHP_VERSION_ID >= 80200
/* Учётные данные скрываются и в стандартном PHP stack trace, а не только в текстах ошибок. */
static void art_sensitive(zend_class_entry *ce, const char *name, uint32_t parameter)
{
    zend_function *function = zend_hash_str_find_ptr(&ce->function_table, name, strlen(name));
    if (function) zend_add_parameter_attribute(function, parameter, ZSTR_KNOWN(ZEND_STR_SENSITIVEPARAMETER), 0);
}
#endif

PHP_MINIT_FUNCTION(artemis)
{
    zend_class_entry entry;
    char proton_version[64];
    (void) type;
    (void) module_number;
    (void) snprintf(proton_version, sizeof(proton_version), "%d.%d.%d", PN_VERSION_MAJOR, PN_VERSION_MINOR, PN_VERSION_POINT);
    REGISTER_STRING_CONSTANT("ARTEMIS_VERSION", PHP_ARTEMIS_VERSION, CONST_CS | CONST_PERSISTENT);
    REGISTER_STRING_CONSTANT("ARTEMIS_PROTON_VERSION", proton_version, CONST_CS | CONST_PERSISTENT);
    memcpy(&art_handlers, zend_get_std_object_handlers(), sizeof(art_handlers));
    art_handlers.offset = XtOffsetOf(art_object, std);
    art_handlers.free_obj = art_free;
    art_handlers.clone_obj = NULL;
    art_handlers.get_gc = art_gc;
    INIT_CLASS_ENTRY(entry, "Artemis\\Exception", NULL);
    art_exception_ce = zend_register_internal_class_ex(&entry, zend_ce_exception);
    zend_declare_property_null(art_exception_ce, "phase", sizeof("phase") - 1, ZEND_ACC_PUBLIC);
    zend_declare_property_null(art_exception_ce, "conditionName", sizeof("conditionName") - 1, ZEND_ACC_PUBLIC);
    zend_declare_property_null(art_exception_ce, "remoteDescription", sizeof("remoteDescription") - 1, ZEND_ACC_PUBLIC);
    zend_declare_property_long(art_exception_ce, "outcome", sizeof("outcome") - 1, 0, ZEND_ACC_PUBLIC);
    zend_declare_property_bool(art_exception_ce, "outcomeUnknown", sizeof("outcomeUnknown") - 1, 0, ZEND_ACC_PUBLIC);
    zend_declare_property_null(art_exception_ce, "results", sizeof("results") - 1, ZEND_ACC_PUBLIC);
    zend_declare_property_long(art_exception_ce, "attempts", sizeof("attempts") - 1, 0, ZEND_ACC_PUBLIC);
    zend_declare_property_long(art_exception_ce, "endpointIndex", sizeof("endpointIndex") - 1, -1, ZEND_ACC_PUBLIC);
    INIT_CLASS_ENTRY(entry, "Artemis\\ConnectionException", NULL);
    art_connection_error_ce = zend_register_internal_class_ex(&entry, art_exception_ce);
    INIT_CLASS_ENTRY(entry, "Artemis\\LinkException", NULL);
    art_link_error_ce = zend_register_internal_class_ex(&entry, art_exception_ce);
    INIT_CLASS_ENTRY(entry, "Artemis\\DeliveryException", NULL);
    art_delivery_error_ce = zend_register_internal_class_ex(&entry, art_exception_ce);
    INIT_CLASS_ENTRY(entry, "Artemis\\TimeoutException", NULL);
    art_timeout_ce = zend_register_internal_class_ex(&entry, art_exception_ce);
    art_connection_ce = ART_REGISTER("Artemis\\Connection", art_connection_methods);
    art_session_ce = ART_REGISTER("Artemis\\Session", art_session_methods);
    art_sender_ce = ART_REGISTER("Artemis\\Sender", art_sender_methods);
    art_receiver_ce = ART_REGISTER("Artemis\\Receiver", art_receiver_methods);
    art_message_ce = ART_REGISTER("Artemis\\Message", art_message_methods);
    art_delivery_ce = ART_REGISTER("Artemis\\Delivery", art_delivery_methods);
    art_transaction_ce = ART_REGISTER("Artemis\\Transaction", art_transaction_methods);
    art_operation_ce = ART_REGISTER("Artemis\\Operation", art_operation_methods);
    art_management_ce = ART_REGISTER("Artemis\\Management", art_management_methods);
    INIT_CLASS_ENTRY(entry, "Artemis\\ConnectionOptions", art_options_methods);
    art_options_ce = zend_register_internal_class(&entry);
    art_options_ce->ce_flags |= ZEND_ACC_FINAL;
#if PHP_VERSION_ID >= 80200
    art_options_ce->ce_flags |= ZEND_ACC_NO_DYNAMIC_PROPERTIES;
#endif
    zend_declare_property_null(art_options_ce, "values", sizeof("values") - 1, ZEND_ACC_PRIVATE);
    INIT_CLASS_ENTRY(entry, "Artemis\\AmqpValue", art_value_methods);
    art_value_ce = zend_register_internal_class(&entry);
    art_value_ce->ce_flags |= ZEND_ACC_FINAL;
#if PHP_VERSION_ID >= 80200
    art_value_ce->ce_flags |= ZEND_ACC_NO_DYNAMIC_PROPERTIES;
#endif
    zend_declare_property_null(art_value_ce, "type", sizeof("type") - 1, ZEND_ACC_PRIVATE);
    zend_declare_property_null(art_value_ce, "value", sizeof("value") - 1, ZEND_ACC_PRIVATE);
#if PHP_VERSION_ID >= 80200
    art_sensitive(art_connection_ce, "open", 3);
    art_sensitive(art_connection_ce, "connect", 0);
    art_sensitive(art_connection_ce, "persistent", 4);
    art_sensitive(art_options_ce, "__construct", 0);
    art_sensitive(art_management_ce, "__construct", 2);
#endif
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

/* Сигнатура совпадает с callback модуля; параметр не скрывает глобальную переменную NTS. */
static void ZEND_MODULE_GLOBALS_CTOR_N(artemis)(void *memory)
{
    zend_artemis_globals *state = memory;
    memset(state, 0, sizeof(*state));
}

static void ZEND_MODULE_GLOBALS_DTOR_N(artemis)(void *memory)
{
    zend_artemis_globals *state = memory;
    art_pool_clear(&state->pool, &state->pool_count);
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
    PHP_MODULE_GLOBALS(artemis),
    PHP_GINIT(artemis),
    PHP_GSHUTDOWN(artemis),
    NULL,
    STANDARD_MODULE_PROPERTIES_EX
};

#ifdef COMPILE_DL_ARTEMIS
#ifdef ZTS
ZEND_TSRMLS_CACHE_DEFINE()
#endif
ZEND_GET_MODULE(artemis)
#endif
