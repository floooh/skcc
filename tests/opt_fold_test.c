// LLM maintained
// Folding tests, see doc/spec/05-optimizer.md (opt/fold). Most values
// become constant only after inlining (the front end folds constant
// expressions), so the tests run the full optimizer.
#include "test.h"
#include "pipe.h"
#include <stdio.h>
#include <string.h>


#define VS "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"

static _skcc_str_t fold_run(const char* funcs, const char* body) {
    char buf[4096];
    snprintf(buf, sizeof(buf), VS "@fs fs\nflat in int mode;\nout vec4 c;\n%s\nvoid main() {\n%s}\n@end\n@program p vs fs\n", funcs, body);
    char* src = (char*)_skcc_arena_alloc(t_arena(), strlen(buf) + 1);
    memcpy(src, buf, strlen(buf) + 1);
    return pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND);
}

static bool fold_has(_skcc_str_t s, const char* text) {
    size_t n = strlen(text);
    for (int i = 0; i + (int)n <= s.len; i++) {
        if (memcmp(s.ptr + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

#define T_HAS(text) do { \
    _skcc_str_t s_ = pipe_source(&tp, _SKCC_SLANG_GLSL410, "fs"); \
    test_state.num_checks++; \
    if (!fold_has(s_, text)) { test_failf(__FILE__, __LINE__, "'%s' not found in:\n%.*s", text, _SKCC_STR_ARG(s_)); return; } \
} while (0)

#define T_HAS_NOT(text) do { \
    _skcc_str_t s_ = pipe_source(&tp, _SKCC_SLANG_GLSL410, "fs"); \
    test_state.num_checks++; \
    if (fold_has(s_, text)) { test_failf(__FILE__, __LINE__, "'%s' found in:\n%.*s", text, _SKCC_STR_ARG(s_)); return; } \
} while (0)

#define T_OK(funcs, body) do { \
    T_EQ_CSTR(fold_run(funcs, body), ""); \
    T_ASSERT(pipe_spirv_valid(pipe_module(&tp, "fs"))); \
    T_ASSERT(pipe_src_valid(&tp)); \
} while (0)

TEST(fold_arith_after_inline) {
    // parameters are forwarded in the block, then folded
    T_OK("float twice(float x) { return x * 2.0 + 1.0; }\n"
        "int imix(int a, int b) { return (a << 2) | (b ^ 1); }\n",
        "    c = vec4(twice(3.0), float(imix(3, 4)), 0.0, 1.0);\n");
    T_HAS("c = vec4(7.0, 13.0, 0.0, 1.0);");
}

TEST(fold_vectors) {
    T_OK("vec4 swz(vec4 v) { return v.wzyx * 2.0; }\n"
        "vec3 lerp3(vec3 a, vec3 b, bvec3 s) { return mix(a, b, s); }\n",
        "    vec3 m = lerp3(vec3(1.0), vec3(2.0), bvec3(true, false, true));\n"
        "    c = swz(vec4(1.0, 2.0, 3.0, 4.0)) + vec4(m, 0.0);\n");
    T_HAS("vec4(10.0, 7.0, 6.0, 2.0)");
}

TEST(fold_ext_functions) {
    T_OK("vec4 f(vec4 v) { return clamp(abs(v), 0.5, 2.0) + floor(v) + step(1.0, v); }\n"
        "float g(float x) { return sin(x); }\n",
        "    c = f(vec4(-3.0, 0.25, 1.5, 1.0)) + vec4(g(1.0));\n");
    // exact functions fold, transcendental ones stay
    T_HAS("vec4(-1.0, 0.5, 3.5, 3.0)");
    T_HAS("sin(1.0)");
}

TEST(fold_no_div_by_zero) {
    T_OK("int idiv(int a, int b) { return a / b; }\n"
        "float fdiv(float a, float b) { return a / b; }\n",
        "    c = vec4(float(idiv(mode, 0)), float(idiv(7, 0)), fdiv(1.0, 0.0), 1.0);\n");
    T_HAS("7 / 0");
    T_HAS("1.0 / 0.0");
}

TEST(fold_float_to_int_range) {
    // conversions out of the integer range stay for the GPU (the front end
    // folds constant expressions with saturation, see 03-glsl-language.md)
    T_OK("int toi(float x) { return int(x); }\nuint tou(float x) { return uint(x); }\n",
        "    c = vec4(float(toi(2.5)), float(toi(1e30)), float(tou(-2.0)), float(tou(7.5)));\n");
    T_HAS("c = vec4(2.0, float(int(1e+30)), float(uint(-2.0)), 7.0);");
}

TEST(fold_int_identities) {
    T_OK("int ident(int x, int one, int zero) { return x * one + zero - zero; }\n",
        "    c = vec4(float(ident(mode, 1, 0)));\n");
    T_HAS("= float(mode);");
    T_HAS_NOT("* 1");
    T_HAS_NOT("+ 0");
}

TEST(fold_float_no_mul_zero) {
    // x * 0.0 is not 0.0 for NaN and Inf
    T_OK("float z(float x, float k) { return x * k; }\n",
        "    c = vec4(z(float(mode), 0.0));\n");
    T_HAS("* 0.0");
}

TEST(fold_branches) {
    T_OK("bool big(int x) { return x > 2; }\n"
        "int sel(int x) { return x + 1; }\n",
        "    float r = 0.0;\n"
        "    if (big(5)) { r = 1.0; } else { r = float(mode); }\n"
        "    switch (sel(2)) { case 1: r += 10.0; break; case 3: r += 20.0; break; default: r += 30.0; break; }\n"
        "    c = vec4(r);\n");
    T_HAS_NOT("if (");
    T_HAS_NOT("10.0");
    T_HAS_NOT("30.0");
    T_HAS("20.0");
}

TEST(fold_select_and_logic) {
    T_OK("float pick(bool b, float x, float y) { return b ? x : y; }\n"
        "bool both(bool a, bool b) { return a && b; }\n",
        "    bool m = mode > 1;\n"
        "    c = vec4(pick(true, float(mode), 2.0), float(both(true, m)), float(both(false, m)), 1.0);\n");
    T_HAS("c = vec4(float(mode), mode > 1 ? 1.0 : 0.0, 0.0, 1.0);");
}

TEST(fold_forwarding_limits) {
    // a store to a part stops the forwarding of the whole variable
    T_OK("",
        "    vec4 v = vec4(1.0);\n"
        "    v.x = float(mode);\n"
        "    c = v;\n");
    T_HAS_NOT("c = vec4(1.0, 1.0, 1.0, 1.0);");
    T_HAS("float(mode)");
}

TEST(fold_keeps_loop_headers) {
    // many 'do { } while (false)': the constant back edges target loop
    // headers (a table of all headers) and stay
    char body[4096];
    int len = snprintf(body, sizeof(body), "    float r = 0.0;\n");
    for (int i = 0; i < 40; i++) {
        len += snprintf(body + len, sizeof(body) - (size_t)len, "    do { r += float(mode + %d); } while (false);\n", i);
    }
    snprintf(body + len, sizeof(body) - (size_t)len, "    c = vec4(r);\n");
    T_OK("", body);
    T_EQ_INT(pipe_count_op(pipe_module(&tp, "fs"), _SKCC_SPV_OP_LOOP_MERGE), 40);
    T_EQ_INT(pipe_count_op(pipe_module(&tp, "fs"), _SKCC_SPV_OP_BRANCH_CONDITIONAL), 40);
}

void suite_opt_fold(void) {
    RUN(fold_arith_after_inline);
    RUN(fold_vectors);
    RUN(fold_ext_functions);
    RUN(fold_no_div_by_zero);
    RUN(fold_float_to_int_range);
    RUN(fold_int_identities);
    RUN(fold_float_no_mul_zero);
    RUN(fold_branches);
    RUN(fold_select_and_logic);
    RUN(fold_forwarding_limits);
    RUN(fold_keeps_loop_headers);
}

// unity build: macros are local to this file
#undef VS
#undef T_HAS
#undef T_HAS_NOT
#undef T_OK
