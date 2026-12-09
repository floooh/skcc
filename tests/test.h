// LLM maintained
// test: minimal test framework (no dependencies).
#pragma once
#include <stdio.h>

typedef struct {
    const char* filter;
    int num_run;
    int num_failed;
    int num_checks;
    bool cur_failed;
    _skcc_arena_t arena;          // reset after each test
} test_state_t;

extern test_state_t test_state;
// scratch diagnostics of the current test (shared by the test files)
static _skcc_diag_t diag;

void test_run(const char* name, void (*fn)(void));
void test_failf(const char* file, int line, const char* fmt, ...);
// skcc_setup() with a logger for internal errors
void test_skcc_setup(void);
// arena for the current test, freed after the test
_skcc_arena_t* t_arena(void);

#define TEST(name) static void name(void)
#define RUN(name) test_run(#name, name)

#define T_ASSERT(c) do { \
    test_state.num_checks++; \
    if (!(c)) { test_failf(__FILE__, __LINE__, "%s", #c); return; } \
} while (0)

#define T_EQ_INT(a, b) do { \
    long long a_ = (long long)(a); long long b_ = (long long)(b); \
    test_state.num_checks++; \
    if (a_ != b_) { test_failf(__FILE__, __LINE__, "%s == %s (%lld != %lld)", #a, #b, a_, b_); return; } \
} while (0)

#define T_EQ_STR(a, b) do { \
    _skcc_str_t a_ = (a); _skcc_str_t b_ = (b); \
    test_state.num_checks++; \
    if (!_skcc_str_eq(a_, b_)) { test_failf(__FILE__, __LINE__, "%s == %s\n  got:      '%.*s'\n  expected: '%.*s'", #a, #b, _SKCC_STR_ARG(a_), _SKCC_STR_ARG(b_)); return; } \
} while (0)

#define T_EQ_CSTR(a, b) T_EQ_STR((a), _skcc_str_from_cstr(b))
