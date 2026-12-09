// LLM maintained
#include "test.h"

TEST(arena_alloc_zeroed_aligned) {
    _skcc_arena_t a;
    _skcc_arena_init(&a, 256);
    for (int i = 1; i < 100; i++) {
        uint8_t* p = (uint8_t*)_skcc_arena_alloc(&a, (size_t)i);
        T_ASSERT(((uintptr_t)p & 15) == 0);
        for (int k = 0; k < i; k++) {
            T_ASSERT(p[k] == 0);
        }
        memset(p, 0xFF, (size_t)i);
    }
    _skcc_arena_free(&a);
}

TEST(arena_large_alloc) {
    _skcc_arena_t a;
    _skcc_arena_init(&a, 64);
    char* p = (char*)_skcc_arena_alloc(&a, 10000);
    p[9999] = 1;
    T_ASSERT(a.total >= 10000);
    _skcc_arena_free(&a);
}

TEST(arena_realloc_in_place) {
    _skcc_arena_t a;
    _skcc_arena_init(&a, 1024);
    char* p = (char*)_skcc_arena_alloc(&a, 16);
    memcpy(p, "hello", 6);
    char* q = (char*)_skcc_arena_realloc(&a, p, 16, 64);
    T_ASSERT(p == q);
    T_EQ_CSTR(_skcc_str_from_cstr(q), "hello");
    T_ASSERT(q[63] == 0);
    _skcc_arena_free(&a);
}

TEST(arena_realloc_copy) {
    _skcc_arena_t a;
    _skcc_arena_init(&a, 1024);
    char* p = (char*)_skcc_arena_alloc(&a, 16);
    memcpy(p, "hello", 6);
    _skcc_arena_alloc(&a, 16);
    char* q = (char*)_skcc_arena_realloc(&a, p, 16, 64);
    T_ASSERT(p != q);
    T_EQ_CSTR(_skcc_str_from_cstr(q), "hello");
    _skcc_arena_free(&a);
}

void suite_base_arena(void) {
    RUN(arena_alloc_zeroed_aligned);
    RUN(arena_large_alloc);
    RUN(arena_realloc_in_place);
    RUN(arena_realloc_copy);
}
