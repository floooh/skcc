// LLM maintained
#include "test.h"

TEST(arr_push_grow) {
    _skcc_int_arr_t a = { 0 };
    for (int i = 0; i < 1000; i++) {
        _skcc_arr_push(t_arena(), &a, i);
    }
    T_EQ_INT(a.len, 1000);
    T_ASSERT(a.cap >= 1000);
    for (int i = 0; i < 1000; i++) {
        T_EQ_INT(a.items[i], i);
    }
    T_EQ_INT(_skcc_arr_last(&a), 999);
}

TEST(arr_reserve_cap) {
    _skcc_int_arr_t a = { 0 };
    _skcc_arr_reserve(t_arena(), &a, 100);
    T_ASSERT(a.cap >= 100);
    T_EQ_INT(a.len, 0);
}

void suite_base_arr(void) {
    RUN(arr_push_grow);
    RUN(arr_reserve_cap);
}
