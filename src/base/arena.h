// LLM maintained
// arena: chunked bump allocator. Free everything at once.
#pragma once
#include "base/base.h"

typedef struct arena_chunk_t arena_chunk_t;

typedef struct {
    arena_chunk_t* head;    // current chunk
    size_t chunk_size;      // default chunk size
    size_t total;           // total bytes allocated by users
} arena_t;

#define ARENA_DEFAULT_CHUNK_SIZE (1 << 20)

// chunk_size 0 selects the default
void arena_init(arena_t* a, size_t chunk_size);
void arena_free(arena_t* a);
// zero-initialized memory, 16-byte aligned, never returns NULL
void* arena_alloc(arena_t* a, size_t size);
// grow in place when ptr is the last allocation, else allocate and copy
void* arena_realloc(arena_t* a, void* ptr, size_t old_size, size_t new_size);

#define ARENA_NEW(a, T) ((T*)arena_alloc((a), sizeof(T)))
#define ARENA_NEW_N(a, T, n) ((T*)arena_alloc((a), sizeof(T) * (size_t)(n)))
