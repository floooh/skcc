// LLM maintained
// arr: growable arrays in arena memory.
//
//  typedef ARR(int) int_arr_t;
//  int_arr_t a = {0};
//  arr_push(arena, &a, 42);
#pragma once
#include "base/arena.h"

#define ARR(T) struct { T* items; int len; int cap; }

// grow storage to at least min_cap items (internal, used by the macros)
void arr_grow_(arena_t* a, void* items_ptr, int* cap, int elem_size, int min_cap);

#define arr_reserve(arena, arr, n) do { \
    if ((arr)->cap < (n)) { \
        arr_grow_((arena), (void*)&(arr)->items, &(arr)->cap, (int)sizeof(*(arr)->items), (n)); \
    } \
} while (0)

#define arr_push(arena, arr, v) do { \
    arr_reserve((arena), (arr), (arr)->len + 1); \
    (arr)->items[(arr)->len++] = (v); \
} while (0)

#define arr_last(arr) ((arr)->items[(arr)->len - 1])
