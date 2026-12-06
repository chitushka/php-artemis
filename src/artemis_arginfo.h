#ifndef ARTEMIS_ARGINFO_H
#define ARTEMIS_ARGINFO_H
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_put_token, 0, 4, IS_VOID, 0)
    ZEND_ARG_TYPE_INFO(0, audience, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, token, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, type, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, expiresAt, IS_LONG, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_persistent, 0, 2, Artemis\\Connection, 0)
    ZEND_ARG_TYPE_INFO(0, poolName, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, host, IS_STRING, 0)
    ART_ARG_DEFAULT(port, IS_LONG, "5672")
    ART_ARG_DEFAULT(username, IS_STRING, "\"\"")
    ART_ARG_DEFAULT(password, IS_STRING, "\"\"")
    ART_ARG_DEFAULT(timeoutMs, IS_LONG, "5000")
#if PHP_VERSION_ID >= 80000
    ZEND_ARG_OBJ_INFO_WITH_DEFAULT_VALUE(0, options, Artemis\\ConnectionOptions, 1, "null")
#else
    ZEND_ARG_OBJ_INFO(0, options, Artemis\\ConnectionOptions, 1)
#endif
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_send_async, 0, 1, Artemis\\Operation, 0)
    ZEND_ARG_OBJ_INFO(0, message, Artemis\\Message, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_receive_async, 0, 0, Artemis\\Operation, 0)
#if PHP_VERSION_ID >= 80000
    ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeoutMs, IS_LONG, 1, "null")
#else
    ZEND_ARG_TYPE_INFO(0, timeoutMs, IS_LONG, 1)
#endif
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_transaction, 0, 0, Artemis\\Transaction, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_transaction_send, 0, 2, IS_VOID, 0)
    ZEND_ARG_OBJ_INFO(0, sender, Artemis\\Sender, 0)
    ZEND_ARG_OBJ_INFO(0, message, Artemis\\Message, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_transaction_accept, 0, 1, IS_VOID, 0)
    ZEND_ARG_OBJ_INFO(0, delivery, Artemis\\Delivery, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_connect, 0, 1, Artemis\\Connection, 0)
    ZEND_ARG_TYPE_INFO(0, endpoints, IS_ARRAY, 0)
    ART_ARG_DEFAULT(timeoutMs, IS_LONG, "5000")
#if PHP_VERSION_ID >= 80000
    ZEND_ARG_OBJ_INFO_WITH_DEFAULT_VALUE(0, options, Artemis\\ConnectionOptions, 1, "null")
#else
    ZEND_ARG_OBJ_INFO(0, options, Artemis\\ConnectionOptions, 1)
#endif
    ART_ARG_DEFAULT(retry, IS_ARRAY, "[]")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_recreate_session, 0, 1, Artemis\\Session, 0)
    ZEND_ARG_OBJ_INFO(0, connection, Artemis\\Connection, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_recreate_sender, 0, 1, Artemis\\Sender, 0)
    ZEND_ARG_OBJ_INFO(0, session, Artemis\\Session, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_recreate_receiver, 0, 1, Artemis\\Receiver, 0)
    ZEND_ARG_OBJ_INFO(0, session, Artemis\\Session, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(ai_connection, 0, 0, 0)
    ART_ARG_DEFAULT(timeoutMs, IS_LONG, "5000")
#if PHP_VERSION_ID >= 80000
    ZEND_ARG_OBJ_INFO_WITH_DEFAULT_VALUE(0, options, Artemis\\ConnectionOptions, 1, "null")
#else
    ZEND_ARG_OBJ_INFO(0, options, Artemis\\ConnectionOptions, 1)
#endif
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
    ART_ARG_DEFAULT(options, IS_ARRAY, "[]")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_receiver, 0, 1, Artemis\\Receiver, 0)
    ZEND_ARG_TYPE_INFO(0, address, IS_STRING, 0)
    ART_ARG_DEFAULT(options, IS_ARRAY, "[]")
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

ZEND_BEGIN_ARG_INFO_EX(ai_options, 0, 0, 0)
    ART_ARG_DEFAULT(values, IS_ARRAY, "[]")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_poll, 0, 0, _IS_BOOL, 0)
    ART_ARG_DEFAULT(timeoutMs, IS_LONG, "0")
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_delivery, 0, 0, Artemis\\Delivery, 1)
#if PHP_VERSION_ID >= 80000
    ZEND_ARG_TYPE_INFO_WITH_DEFAULT_VALUE(0, timeoutMs, IS_LONG, 1, "null")
#else
    ZEND_ARG_TYPE_INFO(0, timeoutMs, IS_LONG, 1)
#endif
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_delivery_message, 0, 0, Artemis\\Message, 0)
ZEND_END_ARG_INFO()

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

ZEND_BEGIN_ARG_INFO_EX(ai_atom_ctor, 0, 0, 2)
    ZEND_ARG_TYPE_INFO(0, type, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, value, IS_STRING, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_set_atom, 0, 1, Artemis\\Message, 0)
    ZEND_ARG_OBJ_INFO(0, value, Artemis\\AmqpValue, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_get_atom, 0, 0, Artemis\\AmqpValue, 1)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_set_node, 0, 1, Artemis\\Message, 0)
    ZEND_ARG_INFO(0, value)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(ai_get_node, 0, 0, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_decode, 0, 1, Artemis\\Message, 0)
    ZEND_ARG_TYPE_INFO(0, encoded, IS_STRING, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_long, 0, 0, IS_LONG, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_batch, 0, 1, IS_ARRAY, 0)
    ZEND_ARG_TYPE_INFO(0, messages, IS_ARRAY, 0)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_section_get, 0, 1, IS_ARRAY, 0)
    ZEND_ARG_TYPE_INFO(0, name, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_last_delivery, 0, 0, Artemis\\Delivery, 1)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_OBJ_INFO_EX(ai_section_set, 0, 2, Artemis\\Message, 0)
    ZEND_ARG_TYPE_INFO(0, name, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, value, IS_ARRAY, 1)
ZEND_END_ARG_INFO()

ZEND_BEGIN_ARG_INFO_EX(ai_management, 0, 0, 2)
    ZEND_ARG_TYPE_INFO(0, provider, IS_STRING, 0)
    ZEND_ARG_TYPE_INFO(0, endpoint, IS_STRING, 0)
    ART_ARG_DEFAULT(options, IS_ARRAY, "[]")
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_management_list, 0, 0, IS_ARRAY, 0)
    ART_ARG_DEFAULT(resource, IS_STRING, "''")
    ART_ARG_DEFAULT(cursor, IS_STRING, "''")
    ART_ARG_DEFAULT(limit, IS_LONG, "100")
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_management_resource, 0, 1, IS_ARRAY, 0)
    ZEND_ARG_TYPE_INFO(0, resource, IS_STRING, 0)
ZEND_END_ARG_INFO()
ZEND_BEGIN_ARG_WITH_RETURN_TYPE_INFO_EX(ai_management_read, 0, 1, IS_ARRAY, 0)
    ZEND_ARG_TYPE_INFO(0, resource, IS_STRING, 0)
    ART_ARG_DEFAULT(attributes, IS_ARRAY, "[]")
ZEND_END_ARG_INFO()

#endif
