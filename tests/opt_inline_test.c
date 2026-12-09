// LLM maintained
// Inliner tests, see doc/spec/05-optimizer.md (opt/inline).
// Each shader runs the full pipeline (inline, fold, dce, GLSL backend) and
// the results are checked with spirv-val and glslangValidator when built.
#include "test.h"
#include "pipe.h"
#include <stdio.h>
#include <string.h>


#define VS "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"

// fragment shader with 'mode' input and 'c' output; funcs before main
static _skcc_str_t inline_run(const char* funcs, const char* body) {
    size_t size = strlen(funcs) + strlen(body) + 512;
    char* src = (char*)_skcc_arena_alloc(t_arena(), size);
    snprintf(src, size, VS "@fs fs\nflat in int mode;\nout vec4 c;\n%s\nvoid main() {\n%s}\n@end\n@program p vs fs\n", funcs, body);
    tp.no_opt = false;
    return pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410) | _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL300ES), PIPE_BACKEND);
}

static bool inline_has(_skcc_str_t s, const char* text) {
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
    if (!inline_has(s_, text)) { test_failf(__FILE__, __LINE__, "'%s' not found in:\n%.*s", text, _SKCC_STR_ARG(s_)); return; } \
} while (0)

// no error, one function, valid SPIR-V and GLSL
#define T_OK(funcs, body) do { \
    T_EQ_CSTR(inline_run(funcs, body), ""); \
    _skcc_spv_module_t* m_ = pipe_module(&tp, "fs"); \
    T_EQ_INT(pipe_count_funcs(m_), 1); \
    T_EQ_INT(pipe_count_op(m_, _SKCC_SPV_OP_FUNCTION_CALL), 0); \
    T_ASSERT(pipe_spirv_valid(m_)); \
    T_ASSERT(pipe_src_valid(&tp)); \
} while (0)

#define FS_LOOPS() pipe_count_op(pipe_module(&tp, "fs"), _SKCC_SPV_OP_LOOP_MERGE)

TEST(inline_single_block) {
    // spliced into the call block: no new blocks, no loop
    T_OK("float twice(float x) { return x * 2.0; }\n",
        "    float a = float(mode);\n"
        "    c = vec4(twice(a), twice(a + 1.0), 0.0, 1.0);\n");
    T_EQ_INT(FS_LOOPS(), 0);
    T_HAS("* 2.0");
}

TEST(inline_top_level_return) {
    // one return at the end of a multi-block function: no wrapper loop
    T_OK("float pos(float x) { float r = 0.0; if (x > 0.0) { r = x; } return r; }\n",
        "    c = vec4(pos(float(mode) - 2.0));\n");
    T_EQ_INT(FS_LOOPS(), 0);
}

TEST(inline_early_return) {
    // returns in an if/else: a one-iteration loop, 'return' is 'break'
    T_OK("float sel(float x) { if (x > 0.5) { return 1.0; } else { return 0.0; } }\n",
        "    c = vec4(sel(float(mode)));\n");
    T_EQ_INT(FS_LOOPS(), 1);
    T_HAS("break;");
}

TEST(inline_return_in_loop) {
    // a return in a loop sets a flag; the loop merge checks it
    T_OK("float find(int n) { for (int i = 0; i < 8; i++) { if (i * i > n) { return float(i); } } return -1.0; }\n",
        "    c = vec4(find(mode));\n");
    T_EQ_INT(FS_LOOPS(), 2);
    T_ASSERT(pipe_count_op(pipe_module(&tp, "fs"), _SKCC_SPV_OP_TYPE_BOOL) >= 1);
}

TEST(inline_return_in_nested_loops) {
    T_OK("float find2(int n) {\n"
        "    for (int i = 0; i < 4; i++) {\n"
        "        for (int j = 0; j < 4; j++) { if (i * j == n) { return float(i + j); } }\n"
        "    }\n"
        "    return 0.0;\n"
        "}\n",
        "    c = vec4(find2(mode));\n");
    T_EQ_INT(FS_LOOPS(), 3);
}

TEST(inline_return_in_switch) {
    T_OK("float pick(int n) {\n"
        "    switch (n) { case 0: return 1.0; case 1: break; default: return 3.0; }\n"
        "    return 2.0;\n"
        "}\n",
        "    c = vec4(pick(mode));\n");
}

TEST(inline_nested_calls) {
    T_OK("float a1(float x) { return x + 1.0; }\n"
        "float a2(float x) { return a1(x) * 2.0; }\n"
        "float a3(float x) { if (x > 1.0) { return a2(x); } return a1(a2(x)); }\n",
        "    c = vec4(a3(float(mode)));\n");
}

TEST(inline_out_params) {
    T_OK("void split(vec4 v, out vec3 rgb, inout float a) { rgb = v.xyz; a *= v.w; }\n",
        "    vec3 rgb; float a = 0.5;\n"
        "    split(vec4(float(mode)), rgb, a);\n"
        "    c = vec4(rgb, a);\n");
}

TEST(inline_opaque_params) {
    T_EQ_CSTR(pipe_run(&tp,
        VS
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "flat in int mode;\nout vec4 c;\n"
        "vec4 get(texture2D t, sampler s, vec2 uv) { return texture(sampler2D(t, s), uv); }\n"
        "void main() { c = get(tex, smp, vec2(float(mode))); }\n"
        "@end\n@program p vs fs\n", _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND), "");
    T_ASSERT(pipe_spirv_valid(pipe_module(&tp, "fs")));
    T_ASSERT(pipe_src_valid(&tp));
    T_HAS("texture(tex_smp, ");
}

TEST(inline_in_loop_parts) {
    // calls with early returns in the condition and the continue block
    T_OK("bool more(int i) { if (i > 6) { return false; } return i < mode; }\n"
        "int step2(int i) { if (i > 3) { return i + 2; } return i + 1; }\n",
        "    float acc = 0.0;\n"
        "    for (int i = 0; more(i); i = step2(i)) { acc += 1.0; }\n"
        "    int k = 0;\n"
        "    do { k++; } while (more(k));\n"
        "    c = vec4(acc, float(k), 0.0, 1.0);\n");
}

TEST(inline_discard) {
    T_OK("void die() { discard; }\n"
        "void maybe(float x) { if (x < 0.0) { discard; } }\n",
        "    if (mode > 3) { die(); }\n"
        "    maybe(float(mode) - 1.0);\n"
        "    c = vec4(1.0);\n");
}

TEST(inline_locals_per_call) {
    // callee locals get own variables; names are copied
    T_OK("float acc3(float x) { float s = 0.0; for (int i = 0; i < 3; i++) { s += x; } return s; }\n",
        "    c = vec4(acc3(1.0), acc3(float(mode)), 0.0, 1.0);\n");
    T_HAS("s = ");
}

TEST(inline_wrapper_in_continue_switch) {
    // review repro: a wrapper loop in a continue block copied into a switch
    T_OK("int next(int i) { if (i > 10) { return i + 2; } return i + 1; }\n",
        "    float s = 0.0;\n"
        "    for (int j = 0; j < mode; j = next(j)) {\n"
        "        switch (j) { case 3: continue; default: s += 1.0; break; }\n"
        "    }\n"
        "    c = vec4(s);\n");
}

TEST(inline_return_after_leaving_if) {
    // both arms of the 'if' leave the loop: its merge is unreachable, the
    // return after the loop is still top-level (no wrapper loop)
    T_OK("float f(float x) { for (int i = 0;; i++) { if (x < float(i)) { break; } else { x += 1.0; continue; } } return x * 2.0; }\n",
        "    c = vec4(f(float(mode)));\n");
    T_EQ_INT(FS_LOOPS(), 1);
}

TEST(inline_one_check_per_merge) {
    // returns in the inner and the outer loop: one flag check per loop merge
    T_OK("float g(int n) {\n"
        "    for (int i = 0; i < 4; i++) {\n"
        "        for (int j = 0; j < 4; j++) { if (i * j == n) { return 1.0; } }\n"
        "        if (i == n) { return 2.0; }\n"
        "    }\n"
        "    return 3.0;\n"
        "}\n",
        "    c = vec4(g(mode));\n");
    // two user 'if' and two checks
    T_EQ_INT(pipe_count_op(pipe_module(&tp, "fs"), _SKCC_SPV_OP_SELECTION_MERGE), 4);
}

TEST(inline_big_switch) {
    // more cases than the old fixed successor buffers
    char* funcs = (char*)_skcc_arena_alloc(t_arena(), 32 * 1024);
    int n = snprintf(funcs, 32 * 1024, "float big(int x) {\n    switch (x) {\n");
    for (int i = 0; i < 600; i++) {
        n += snprintf(funcs + n, (size_t)(32 * 1024 - n), "    case %d: return %d.0;\n", i, i % 7);
    }
    snprintf(funcs + n, (size_t)(32 * 1024 - n), "    default: break;\n    }\n    return -1.0;\n}\n");
    char buf[40000];
    snprintf(buf, sizeof(buf), VS "@fs fs\nflat in int mode;\nout vec4 c;\n%s\nvoid main() {\n    c = vec4(big(mode));\n}\n@end\n@program p vs fs\n", funcs);
    char* src = (char*)_skcc_arena_alloc(t_arena(), strlen(buf) + 1);
    memcpy(src, buf, strlen(buf) + 1);
    tp.no_opt = false;
    T_EQ_CSTR(pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND), "");
    T_ASSERT(pipe_spirv_valid(pipe_module(&tp, "fs")));
    T_HAS("case 599:");
}

// a, then n lines from a format with the line number (and the number - 1), then b
static char* inline_lines(const char* a, int first, int n, const char* fmt, const char* b) {
    size_t size = strlen(a) + (size_t)n * (strlen(fmt) + 24) + strlen(b) + 1;
    char* s = (char*)_skcc_arena_alloc(t_arena(), size);
    size_t len = (size_t)snprintf(s, size, "%s", a);
    for (int i = first; i < first + n; i++) {
        len += (size_t)snprintf(s + len, size - len, fmt, i, i - 1);
    }
    snprintf(s + len, size - len, "%s", b);
    return s;
}

TEST(inline_many_calls) {
    // many calls of a helper with two returns, one wrapper loop per call
    // (the inliner goes once over the caller, not once per call)
    T_OK("float h(float x) { if (x > 4.0) { return x * 0.5; } return x + 1.0; }\n",
        inline_lines("    float a = float(mode);\n", 0, 300, "    a += h(a + float(%d + %d));\n", "    c = vec4(a);\n"));
    T_EQ_INT(FS_LOOPS(), 300);
    T_HAS("* 0.5");
}

TEST(inline_long_chain) {
    // f1 .. f200: each calls the one before. The value of a call is the
    // value of a call that is inlined later: the replacement follows the
    // chain, and fold gets 2 + 200 for f200(1.0).
    T_OK(inline_lines("float f0(float x) { return x * 2.0; }\n", 1, 200, "float f%d(float x) { return f%d(x) + 1.0; }\n", ""),
        "    c = vec4(f200(1.0), f200(float(mode)), 0.0, 1.0);\n");
    T_HAS("c = vec4(202.0, ");
}

void suite_opt_inline(void) {
    RUN(inline_single_block);
    RUN(inline_top_level_return);
    RUN(inline_early_return);
    RUN(inline_return_in_loop);
    RUN(inline_return_in_nested_loops);
    RUN(inline_return_in_switch);
    RUN(inline_nested_calls);
    RUN(inline_out_params);
    RUN(inline_opaque_params);
    RUN(inline_in_loop_parts);
    RUN(inline_discard);
    RUN(inline_locals_per_call);
    RUN(inline_wrapper_in_continue_switch);
    RUN(inline_return_after_leaving_if);
    RUN(inline_one_check_per_merge);
    RUN(inline_big_switch);
    RUN(inline_many_calls);
    RUN(inline_long_chain);
}

// unity build: macros are local to this file
#undef VS
#undef T_HAS
#undef T_OK
#undef FS_LOOPS
