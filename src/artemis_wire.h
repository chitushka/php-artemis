#ifndef ARTEMIS_WIRE_H
#define ARTEMIS_WIRE_H
#include <stdbool.h>
#include <stddef.h>

typedef struct { unsigned id; size_t start, value, end; } art_wire_section;
bool art_wire_split(const char *bytes, size_t length, size_t nodes, unsigned depth,
    art_wire_section *sections, size_t capacity, size_t *count);
const char *art_wire_section_name(unsigned id);

/* Проверка ограничивает сложность входа до выделения дерева значений Proton. */
bool art_wire_validate(const char *bytes, size_t length, size_t nodes, unsigned depth);
bool art_utf8_validate(const char *bytes, size_t length);
#endif
