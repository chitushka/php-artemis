#ifndef PHP_ARTEMIS_H
#define PHP_ARTEMIS_H

#include "main/php_version.h"
/* Заголовок PHP 8.4 выбирает отсутствующий в MSVC max_align_t при включённом C11. */
#if defined(_MSC_VER) && PHP_VERSION_ID >= 80400 && PHP_VERSION_ID < 80500
typedef union {
    char c; short s; int i; long l; long long ll;
    float f; double d; long double ld; void *p; void (*fun)(void);
} art_php84_max_align_t;
#define max_align_t art_php84_max_align_t
#endif

/* Сужения во внешних inline-функциях Zend проверяются самим PHP. */
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244 4267)
#endif
#include "php.h"
#if defined(_MSC_VER) && PHP_VERSION_ID >= 80400 && PHP_VERSION_ID < 80500
#undef max_align_t
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#if defined(ZTS) && defined(COMPILE_DL_ARTEMIS)
ZEND_TSRMLS_CACHE_EXTERN()
#endif

extern zend_module_entry artemis_module_entry;
#define phpext_artemis_ptr &artemis_module_entry
#define PHP_ARTEMIS_VERSION "0.3.0"

#if PHP_VERSION_ID < 70400 || PHP_VERSION_ID >= 80600
#error Поддерживаются только PHP 7.4 и PHP 8.0–8.5
#endif

#if ZEND_MODULE_API_NO < 20190902
#error Требуется API Zend Engine версии PHP 7.4 или новее
#endif

#endif
