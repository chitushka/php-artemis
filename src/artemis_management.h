#ifndef ARTEMIS_MANAGEMENT_H
#define ARTEMIS_MANAGEMENT_H
#include "artemis_core.h"
#include "Zend/zend_smart_str.h"

bool art_management_json(const char *bytes, size_t length, zval *output, size_t *budget);
zval *art_management_member(zval *node, const char *name);
zval *art_management_value(zval *node);
const char *art_management_text(zval *node);
void art_management_quote(smart_str *buffer, const char *bytes, size_t length);

#endif
