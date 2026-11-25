#ifndef PHP_ARTEMIS_H
#define PHP_ARTEMIS_H

#include "php.h"

extern zend_module_entry artemis_module_entry;
#define phpext_artemis_ptr &artemis_module_entry
#define PHP_ARTEMIS_VERSION "0.1.0"

#if PHP_VERSION_ID < 70400 || PHP_VERSION_ID >= 80600
#error Поддерживаются только PHP 7.4 и PHP 8.0–8.5
#endif

#if ZEND_MODULE_API_NO < 20190902
#error Требуется API Zend Engine версии PHP 7.4 или новее
#endif

#endif
