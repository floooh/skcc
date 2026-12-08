// LLM maintained
#include "test.h"
#include "base/arr.h"

typedef ARR(int) int_arr_t;

TEST(arr_push_grow) {
    int_arr_t a = { 0 };
    for (int i = 0; i < 1000; i++) {
        arr_push(t_arena(), &a, i);
    }
    T_EQ_INT(a.len, 1000);
    T_ASSERT(a.cap >= 1000);
    for (int i = 0; i < 1000; i++) {
        T_EQ_INT(a.items[i], i);
    }
    T_EQ_INT(arr_last(&a), 999);
}

TEST(arr_reserve_cap) {
    int_arr_t a = { 0 };
    arr_reserve(t_arena(), &a, 100);
    T_ASSERT(a.cap >= 100);
    T_EQ_INT(a.len, 0);
}

void suite_base_arr(void) {
    RUN(arr_push_grow);
    RUN(arr_reserve_cap);
}
