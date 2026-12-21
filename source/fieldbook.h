#pragma once
#include "world.h"

enum { FIELD_PAGE = 12 };
typedef struct {
    uint8_t ids[ANIMAL_KINDS];
    int climate, count, cursor;
} FieldBook;

static inline void field_open(FieldBook *b, int climate, int preferred) {
    b->climate = climate;
    b->count = world_field_list(climate, b->ids);
    b->cursor = 0;
    for (int i = 0; i < b->count; ++i)
        if (b->ids[i] == preferred) b->cursor = i;
}
static inline int field_first(const FieldBook *b) {
    return b->cursor / FIELD_PAGE * FIELD_PAGE;
}
static inline int field_pages(const FieldBook *b) {
    return (b->count + FIELD_PAGE - 1) / FIELD_PAGE;
}
static inline void field_page(FieldBook *b, int step) {
    int n = field_pages(b);
    int page = (b->cursor / FIELD_PAGE + step + n) % n;
    b->cursor = page * FIELD_PAGE + b->cursor % FIELD_PAGE;
    if (b->cursor >= b->count) b->cursor = b->count - 1;
}
static inline void field_move(FieldBook *b, int step) {
    b->cursor = (b->cursor + step + b->count) % b->count;
}
