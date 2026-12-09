// LLM maintained
// Hash map tests: string and word keys, value changes, growth, key copies.
#include "test.h"

TEST(map_str_keys) {
    _skcc_map_t m;
    _skcc_map_init(&m, t_arena());
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("a")), -1);
    _skcc_map_set_str(&m, _SKCC_STR("a"), 1);
    _skcc_map_set_str(&m, _SKCC_STR("b"), 2);
    _skcc_map_set_str(&m, _SKCC_STR(""), 3);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("a")), 1);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("b")), 2);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("")), 3);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("ab")), -1);
    T_EQ_INT(m.len, 3);
    // a new value for a key, -1 is the value for "none"
    _skcc_map_set_str(&m, _SKCC_STR("a"), 10);
    _skcc_map_set_str(&m, _SKCC_STR("b"), -1);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("a")), 10);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("b")), -1);
    T_EQ_INT(m.len, 3);
}

TEST(map_key_copy) {
    _skcc_map_t m;
    _skcc_map_init(&m, t_arena());
    char buf[4] = { 'x', 'y', 'z', 0 };
    _skcc_map_set_str(&m, _skcc_str_from_cstr(buf), 7);
    buf[0] = 'q';
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("xyz")), 7);
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("qyz")), -1);
}

TEST(map_words_keys) {
    _skcc_map_t m;
    _skcc_map_init(&m, t_arena());
    uint32_t a[3] = { 43, 5, 0x3F800000u };
    uint32_t b[3] = { 43, 5, 0x40000000u };
    _skcc_map_set_words(&m, a, 3, 100);
    T_EQ_INT(_skcc_map_get_words(&m, a, 3), 100);
    T_EQ_INT(_skcc_map_get_words(&m, b, 3), -1);
    // a prefix is another key
    T_EQ_INT(_skcc_map_get_words(&m, a, 2), -1);
    _skcc_map_set_words(&m, a, 2, 200);
    T_EQ_INT(_skcc_map_get_words(&m, a, 2), 200);
    T_EQ_INT(_skcc_map_get_words(&m, a, 3), 100);
    _skcc_map_set_words(&m, 0, 0, 300);
    T_EQ_INT(_skcc_map_get_words(&m, 0, 0), 300);
}

TEST(map_grow) {
    _skcc_map_t m;
    _skcc_map_init(&m, t_arena());
    for (int i = 0; i < 5000; i++) {
        _skcc_map_set_str(&m, _skcc_str_fmt(t_arena(), "name%d", i), i);
    }
    T_EQ_INT(m.len, 5000);
    // at most half of the slots are used, the size is a power of 2
    T_ASSERT((m.len * 2) <= m.cap);
    T_EQ_INT(m.cap & (m.cap - 1), 0);
    for (int i = 0; i < 5000; i++) {
        _skcc_str_t key = _skcc_str_fmt(t_arena(), "name%d", i);
        T_EQ_INT(_skcc_map_get_str(&m, key), i);
    }
    T_EQ_INT(_skcc_map_get_str(&m, _SKCC_STR("name5000")), -1);
    // the hash does not depend on the key address
    char k1[] = "abc";
    char k2[] = "abc";
    T_EQ_INT(_skcc_map_hash(k1, 3), _skcc_map_hash(k2, 3));
}

void suite_base_map(void) {
    RUN(map_str_keys);
    RUN(map_key_copy);
    RUN(map_words_keys);
    RUN(map_grow);
}
