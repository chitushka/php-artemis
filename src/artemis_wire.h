#ifndef ARTEMIS_WIRE_H
#define ARTEMIS_WIRE_H
#include <stdbool.h>
#include <stddef.h>

/* Проверка ограничивает сложность входа до выделения дерева значений Proton. */
bool art_wire_validate(const char *bytes, size_t length, size_t nodes, unsigned depth);
bool art_utf8_validate(const char *bytes, size_t length);
#endif
