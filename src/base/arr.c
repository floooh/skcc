// LLM maintained
#include "base/arr.h"

void arr_grow_(arena_t* a, void* items_ptr, int* cap, int elem_size, int min_cap) {
    SKCC_ASSERT(a && items_ptr && cap && (elem_size > 0));
    void* items;
    memcpy(&items, items_ptr, sizeof(void*));
    int new_cap = (*cap < 8) ? 8 : (*cap * 2);
    while (new_cap < min_cap) {
        new_cap *= 2;
    }
    items = arena_realloc(a, items, (size_t)*cap * (size_t)elem_size, (size_t)new_cap * (size_t)elem_size);
    memcpy(items_ptr, &items, sizeof(void*));
    *cap = new_cap;
}
