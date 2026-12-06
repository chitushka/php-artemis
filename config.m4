PHP_ARG_WITH([artemis], [поддержка Artemis AMQP 1.0],
  [AS_HELP_STRING([--with-artemis], [Собрать расширение с Qpid Proton C])], [no])

if test "$PHP_ARTEMIS" != "no"; then
  PKG_CHECK_MODULES([PROTON], [libqpid-proton-core >= 0.37 libqpid-proton-proactor >= 0.37])
  PHP_EVAL_INCLINE([$PROTON_CFLAGS])
  PHP_EVAL_LIBLINE([$PROTON_LIBS], [ARTEMIS_SHARED_LIBADD])
  PHP_CHECK_LIBRARY([qpid-proton-proactor], [pn_proactor_connect2], [
    PHP_ADD_LIBRARY([qpid-proton-proactor], [1], [ARTEMIS_SHARED_LIBADD])
  ], [AC_MSG_ERROR([Не найдена библиотека Qpid Proton proactor])], [$PROTON_LIBS])
  artemis_saved_CPPFLAGS="$CPPFLAGS"
  CPPFLAGS="$CPPFLAGS $PROTON_CFLAGS"
  AC_CHECK_HEADERS([proton/proactor.h], [], [AC_MSG_ERROR([Не найдены заголовки Proton])])
  CPPFLAGS="$artemis_saved_CPPFLAGS"
  PHP_SUBST([ARTEMIS_SHARED_LIBADD])
  PHP_NEW_EXTENSION([artemis], [artemis.c src/artemis_objects.c src/artemis_values.c src/artemis_transport.c src/artemis_bindings.c src/artemis_cbs.c src/artemis_remote.c src/artemis_failover.c src/artemis_transaction.c src/artemis_websocket.c src/artemis_async.c src/artemis_pool.c src/artemis_message.c src/artemis_wire.c src/artemis_wire_scan.c src/artemis_sections.c src/artemis_value_codec.c src/artemis_message_wire.c src/artemis_delivery_info.c src/artemis_management.c src/artemis_management_json.c], [$ext_shared],, [-DZEND_ENABLE_STATIC_TSRMLS_CACHE=1 -std=c99 -Wall -Wextra -Werror])
  PHP_ADD_MAKEFILE_FRAGMENT
fi
