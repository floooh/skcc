// LLM maintained
#include "base/arena.h"
#include <stdlib.h>

#define ARENA_ALIGN (16)

struct arena_chunk_t {
    arena_chunk_t* next;
    size_t size;
    size_t used;
    size_t last;        // offset of the last allocation
    uint8_t data[];     // header is 32 bytes, so data is 16-byte aligned
};

static size_t align_up(size_t v) {
    return (v + (ARENA_ALIGN - 1)) & ~(size_t)(ARENA_ALIGN - 1);
}

void arena_init(arena_t* a, size_t chunk_size) {
    SKCC_ASSERT(a);
    memset(a, 0, sizeof(*a));
    a->chunk_size = (chunk_size == 0) ? ARENA_DEFAULT_CHUNK_SIZE : chunk_size;
}

void arena_free(arena_t* a) {
    SKCC_ASSERT(a);
    arena_chunk_t* c = a->head;
    while (c) {
        arena_chunk_t* next = c->next;
        free(c);
        c = next;
    }
    a->head = 0;
    a->total = 0;
}

static arena_chunk_t* new_chunk(arena_t* a, size_t min_size) {
    size_t size = SKCC_MAX(a->chunk_size, min_size);
    arena_chunk_t* c = (arena_chunk_t*)malloc(sizeof(arena_chunk_t) + size);
    if (!c) {
        skcc_fatal("out of memory");
    }
    c->next = a->head;
    c->size = size;
    c->used = 0;
    c->last = 0;
    a->head = c;
    return c;
}

void* arena_alloc(arena_t* a, size_t size) {
    SKCC_ASSERT(a && (a->chunk_size > 0));
    size = align_up(SKCC_MAX(size, (size_t)1));
    arena_chunk_t* c = a->head;
    if (!c || ((c->size - c->used) < size)) {
        c = new_chunk(a, size);
    }
    void* ptr = c->data + c->used;
    c->last = c->used;
    c->used += size;
    a->total += size;
    memset(ptr, 0, size);
    return ptr;
}

void* arena_realloc(arena_t* a, void* ptr, size_t old_size, size_t new_size) {
    SKCC_ASSERT(a);
    if (!ptr) {
        return arena_alloc(a, new_size);
    }
    if (new_size <= old_size) {
        return ptr;
    }
    arena_chunk_t* c = a->head;
    size_t old_aligned = align_up(SKCC_MAX(old_size, (size_t)1));
    size_t new_aligned = align_up(new_size);
    if (c && ((uint8_t*)ptr == (c->data + c->last)) && ((c->last + new_aligned) <= c->size)) {
        // last allocation: grow in place
        memset(c->data + c->last + old_aligned, 0, new_aligned - old_aligned);
        c->used = c->last + new_aligned;
        a->total += new_aligned - old_aligned;
        return ptr;
    }
    void* new_ptr = arena_alloc(a, new_size);
    memcpy(new_ptr, ptr, old_size);
    return new_ptr;
}
