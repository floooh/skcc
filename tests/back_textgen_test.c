// LLM maintained
// Shared text backend tests (names, literals, control flow walker),
// see doc/spec/07-backends.md (Shared rules). The walker runs through
// the GLSL backend, the only backend with all hooks.
#include "test.h"
#include "pipe.h"
#include <stdio.h>
#include <string.h>
#include <math.h>


static bool reserved(_skcc_str_t s) {
    return _skcc_str_eq(s, _SKCC_STR("input"));
}

static void textgen_init(_skcc_tg_t* g, _skcc_spv_module_t* m, _skcc_strbuf_t* sb, _skcc_diag_t* d) {
    _skcc_spv_init(m, t_arena());
    _skcc_sb_init(sb, t_arena());
    _skcc_diag_init(d, t_arena());
    _skcc_tg_init(g, &(_skcc_tg_desc_t){ .a = t_arena(), .d = d, .m = m, .out = sb, .hooks = { .reserved = reserved } });
}

TEST(textgen_unique) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    textgen_init(&g, &m, &sb, &d);
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("a__b"), 1), "a_b");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("gl_x"), 2), "gl_x_");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("_12"), 3), "_12_");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("input"), 4), "input_");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("x"), 5), "x");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("x"), 6), "x_6");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("y_"), 7), "y_");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("y_"), 8), "y_8");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("y__"), 9), "y_9");
    // "<name>_<id>" is used too: a counter suffix until the name is free
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("t_92"), 10), "t_92");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("t"), 11), "t");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("t_92_1"), 12), "t_92_1");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("t"), 92), "t_92_2");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("t"), 92), "t_92_3");
    // never a temporary name "_<n>"
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("_"), 13), "_");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("_"), 14), "_14_1");
}

// sorted word lists: binary search
TEST(textgen_sorted_has) {
    static const char* words[] = { "Ab", "a", "ab", "abc", "b" };
    for (int i = 0; i < 5; i++) {
        T_ASSERT(_skcc_tg_sorted_has(words, 5, _skcc_str_from_cstr(words[i])));
    }
    T_ASSERT(!_skcc_tg_sorted_has(words, 5, _SKCC_STR("")));
    T_ASSERT(!_skcc_tg_sorted_has(words, 5, _SKCC_STR("A")));
    T_ASSERT(!_skcc_tg_sorted_has(words, 5, _SKCC_STR("aa")));
    T_ASSERT(!_skcc_tg_sorted_has(words, 5, _SKCC_STR("c")));
    T_ASSERT(!_skcc_tg_sorted_has(words, 0, _SKCC_STR("a")));
}

// each error once, also after more than 16 different errors
TEST(textgen_error_once) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    textgen_init(&g, &m, &sb, &d);
    static char msgs[40][16];
    for (int i = 0; i < 40; i++) {
        snprintf(msgs[i], sizeof(msgs[i]), "error %d", i);
    }
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 40; i++) {
            _skcc_tg_error_once(&g, msgs[i]);
        }
    }
    T_EQ_INT(d.num_errors, 40);
    T_ASSERT(!g.ok);
}

TEST(textgen_float_literal) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    textgen_init(&g, &m, &sb, &d);
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 1.0f), "1.0");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, -2.0f), "-2.0");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 0.5f), "0.5");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 0.1f), "0.1");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 0.47942555f), "0.47942555");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 10.0f), "10.0");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 1e10f), "1e+10");
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 0.00001f), "1e-05");
    volatile float zero = 0.0f;    // MSVC rejects a constant division by zero
    T_EQ_CSTR(_skcc_tg_float_literal(&g, 1.0f / zero), "(1.0 / 0.0)");
}

static _skcc_str_t gen_fs(const char* fs_body) {
    char src[2048];
    snprintf(src, sizeof(src),
        "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"
        "@fs fs\nflat in int mode;\nout vec4 c;\nvoid main() {\n%s}\n@end\n@program p vs fs\n", fs_body);
    char* s = (char*)_skcc_arena_alloc(t_arena(), strlen(src) + 1);
    memcpy(s, src, strlen(src) + 1);
    // the walker and forwarding of textgen, without optimizer changes
    tp.no_opt = true;
    return pipe_run(&tp, s, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND);
}

static bool textgen_has(_skcc_str_t s, const char* text) {
    size_t n = strlen(text);
    for (int i = 0; i + (int)n <= s.len; i++) {
        if (memcmp(s.ptr + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

#define T_HAS(s, text) do { \
    test_state.num_checks++; \
    if (!textgen_has(s, text)) { test_failf(__FILE__, __LINE__, "'%s' not found in:\n%.*s", text, _SKCC_STR_ARG(s)); return; } \
} while (0)

#define T_HAS_NOT(s, text) do { \
    test_state.num_checks++; \
    if (textgen_has(s, text)) { test_failf(__FILE__, __LINE__, "'%s' found in:\n%.*s", text, _SKCC_STR_ARG(s)); return; } \
} while (0)

static _skcc_spv_inst_t* find_op(_skcc_spv_module_t* m, uint16_t op) {
    for (const _skcc_spv_func_t* f = m->first_func; f; f = f->next) {
        for (const _skcc_spv_block_t* b = f->first; b; b = b->next) {
            for (_skcc_spv_inst_t* i = b->insts.first; i; i = i->next) {
                if (i->op == op) {
                    return i;
                }
            }
        }
    }
    return 0;
}

TEST(textgen_switch_case_to_merge) {
    // lowering gives each case its own block; an optimizer may send an empty
    // case straight to the merge, the label must stay
    T_EQ_CSTR(gen_fs(
        "    float acc = 1.0;\n"
        "    switch (mode) { case 1: acc = 3.0; break; default: acc = 2.0; break; }\n"
        "    c = vec4(acc);\n"), "");
    int fs = _skcc_input_find_snippet(&tp.input, _SKCC_STR("fs"));
    _skcc_spv_module_t* m = &tp.mods[fs];
    _skcc_spv_inst_t* sw = find_op(m, _SKCC_SPV_OP_SWITCH);
    _skcc_spv_inst_t* sm = find_op(m, _SKCC_SPV_OP_SELECTION_MERGE);
    T_ASSERT(sw && sm && (sw->num_ops == 4));
    sw->ops[3] = sm->ops[0];
    _skcc_back_res_t r = _skcc_glsl_gen(t_arena(), &tp.diag, tp.input.snippets.items[fs].loc, m, &tp.stages[fs], _SKCC_SLANG_GLSL410, 0);
    T_ASSERT(r.ok);
    T_HAS(r.src, "        case 1:\n        {\n            break;\n        }\n");
    T_HAS(r.src, "default:");
}

TEST(textgen_loops) {
    T_EQ_CSTR(gen_fs(
        "    float acc = 0.0;\n"
        "    int i = 0;\n"
        "    while (i < mode) { acc += 1.0; i++; }\n"
        "    do { acc *= 0.5; i--; } while (i > 0);\n"
        "    for (int k = 0; k < 4; k++) { if (k == mode) { break; } if (k == 1) { continue; } acc += 2.0; }\n"
        "    c = vec4(acc);\n"), "");
    _skcc_str_t s = pipe_source(&tp, _SKCC_SLANG_GLSL410, "fs");
    T_HAS(s, "for (;;)");
    T_HAS(s, "if (!(i < mode))\n        {\n            break;\n        }\n");
    T_HAS(s, "break;");
    // the continue block is copied before 'continue;'
    T_HAS(s, "k = k + 1;\n            continue;\n");
}

TEST(textgen_forwarding) {
    // single-use pure values go inline, loads don't move over stores
    T_EQ_CSTR(gen_fs(
        "    float a = float(mode);\n"
        "    float b = a * 2.0 + 1.0;\n"
        "    float t = a;\n"
        "    a = 5.0;\n"
        "    c = vec4(b, t, a, 0.0);\n"), "");
    _skcc_str_t s = pipe_source(&tp, _SKCC_SLANG_GLSL410, "fs");
    T_HAS(s, "b = a * 2.0 + 1.0;");
    T_HAS(s, "a = 5.0;");
    T_HAS_NOT(s, "return;");
}

static void init_tg(_skcc_tg_t* g, _skcc_spv_module_t* m, _skcc_strbuf_t* sb, _skcc_diag_t* d) {
    _skcc_sb_init(sb, t_arena());
    _skcc_diag_init(d, t_arena());
    _skcc_tg_init(g, &(_skcc_tg_desc_t){ .a = t_arena(), .d = d, .m = m, .out = sb, .hooks = { .reserved = reserved } });
}

TEST(textgen_member_names) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    _skcc_spv_init(&m, t_arena());
    uint32_t f = _skcc_spv_type_float(&m, 32);
    uint32_t st = _skcc_spv_type_distinct(&m, _SKCC_SPV_OP_TYPE_STRUCT, (uint32_t[]){ f, f }, 2);
    _skcc_spv_member_name(&m, st, 0, _SKCC_STR("input"));
    init_tg(&g, &m, &sb, &d);
    // reserved member names get a '_', unless the target keeps member names (GLSL)
    T_EQ_CSTR(_skcc_tg_member_name(&g, st, 0), "input_");
    T_EQ_CSTR(_skcc_tg_member_name(&g, st, 1), "_m1");
    g.opts.keep_member_names = true;
    T_EQ_CSTR(_skcc_tg_member_name(&g, st, 0), "input");
}

TEST(textgen_name_index) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    _skcc_spv_init(&m, t_arena());
    uint32_t f = _skcc_spv_type_float(&m, 32);
    uint32_t st = _skcc_spv_type_distinct(&m, _SKCC_SPV_OP_TYPE_STRUCT, (uint32_t[]){ f, f, f }, 3);
    // the first OpName counts, the first non-empty OpMemberName counts
    _skcc_spv_name(&m, st, _SKCC_STR("first"));
    _skcc_spv_name(&m, st, _SKCC_STR("second"));
    _skcc_spv_member_name(&m, st, 0, _SKCC_STR(""));
    _skcc_spv_member_name(&m, st, 0, _SKCC_STR("m0"));
    _skcc_spv_member_name(&m, st, 1, _SKCC_STR("m1"));
    _skcc_spv_member_name(&m, st, 1, _SKCC_STR("other"));
    init_tg(&g, &m, &sb, &d);
    T_EQ_CSTR(_skcc_tg_opname(&g, st), "first");
    T_EQ_CSTR(_skcc_tg_opname(&g, f), "");
    T_EQ_CSTR(_skcc_tg_opname(&g, m.bound + 10), "");
    T_EQ_CSTR(_skcc_tg_member_name(&g, st, 0), "m0");
    T_EQ_CSTR(_skcc_tg_member_name(&g, st, 1), "m1");
    T_EQ_CSTR(_skcc_tg_member_name(&g, st, 2), "_m2");
    T_EQ_CSTR(_skcc_tg_member_name(&g, f, 0), "_m0");
}

TEST(textgen_used_names) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    textgen_init(&g, &m, &sb, &d);
    // fixed names (interface, resources) and names marked as used are taken
    _skcc_tg_fix_name(&g, 1, _SKCC_STR("pos"));
    _skcc_tg_use_name(&g, _SKCC_STR("stage_input"));
    _skcc_tg_use_name(&g, _SKCC_STR("v_5"));
    T_ASSERT(_skcc_tg_name_used(&g, _SKCC_STR("pos")));
    T_ASSERT(_skcc_tg_name_used(&g, _SKCC_STR("stage_input")));
    T_ASSERT(!_skcc_tg_name_used(&g, _SKCC_STR("stage_inpu")));
    T_ASSERT(!_skcc_tg_name_used(&g, _SKCC_STR("")));
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("pos"), 2), "pos_2");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("stage_input"), 3), "stage_input_3");
    // a user name that is the generated "<name>_<id>": the counter suffix
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("v"), 4), "v");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("v"), 5), "v_5_1");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("v_5_2"), 6), "v_5_2");
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("v"), 5), "v_5_3");
    // many names: each check is a map lookup
    char buf[32];
    for (int i = 0; i < 1000; i++) {
        snprintf(buf, sizeof(buf), "n%d", i);
        T_EQ_CSTR(_skcc_tg_unique(&g, _skcc_str_from_cstr(buf), (uint32_t)(100 + i)), buf);
    }
    T_EQ_CSTR(_skcc_tg_unique(&g, _SKCC_STR("n999"), 7), "n999_7");
}

// vertex shader "v = a; v += 1.0;" n times: a chain of n dependent adds
static const char* add_chain_src(int n) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nin float a;\nvoid main() {\n    float v = a;\n");
    for (int i = 0; i < n; i++) {
        _skcc_sb_puts(&sb, "    v += 1.0;\n");
    }
    _skcc_sb_puts(&sb, "    gl_Position = vec4(v);\n}\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

// number of lines with text
static int count_lines_with(_skcc_str_t s, const char* text) {
    int n = 0;
    int start = 0;
    for (int i = 0; i <= s.len; i++) {
        if ((i == s.len) || (s.ptr[i] == '\n')) {
            if (textgen_has((_skcc_str_t){ .ptr = s.ptr + start, .len = i - start }, text)) {
                n++;
            }
            start = i + 1;
        }
    }
    return n;
}

// temporary "_<n>" declared on the first line with text, "" when there is none
static const char* first_temp_with(_skcc_str_t s, const char* text) {
    int start = 0;
    for (int i = 0; i <= s.len; i++) {
        if ((i == s.len) || (s.ptr[i] == '\n')) {
            _skcc_str_t line = { .ptr = s.ptr + start, .len = i - start };
            if (textgen_has(line, text)) {
                for (int k = 0; k + 1 < line.len; k++) {
                    if ((line.ptr[k] == '_') && (line.ptr[k + 1] >= '0') && (line.ptr[k + 1] <= '9')) {
                        int e = k + 1;
                        while ((e < line.len) && (line.ptr[e] >= '0') && (line.ptr[e] <= '9')) {
                            e++;
                        }
                        return _skcc_str_cstr(t_arena(), (_skcc_str_t){ .ptr = line.ptr + k, .len = e - k });
                    }
                }
                return "";
            }
            start = i + 1;
        }
    }
    return "";
}

TEST(textgen_expr_depth) {
    static const _skcc_slang_t slangs[] = { _SKCC_SLANG_GLSL410, _SKCC_SLANG_GLSL300ES, _SKCC_SLANG_HLSL5, _SKCC_SLANG_METAL_MACOS, _SKCC_SLANG_WGSL };
    uint32_t bits = 0;
    for (int i = 0; i < _SKCC_COUNTOF(slangs); i++) {
        bits |= _SKCC_SLANG_BIT(slangs[i]);
    }
    tp.no_opt = false;
    // the load of 'a' and n - 1 forwarded adds (the last add is used 4 times,
    // it gets a temporary): depth n, at the limit one expression
    T_EQ_CSTR(pipe_run(&tp, add_chain_src(_SKCC_TG_MAX_EXPR_DEPTH), bits, PIPE_BACKEND), "");
    for (int i = 0; i < _SKCC_COUNTOF(slangs); i++) {
        _skcc_str_t s = pipe_source(&tp, slangs[i], "vs");
        const char* two = (slangs[i] == _SKCC_SLANG_WGSL) ? "+ 1.0f + 1.0f" : "+ 1.0 + 1.0";
        T_EQ_INT(count_lines_with(s, "+ 1.0"), 1);
        T_EQ_INT(count_lines_with(s, two), 1);
    }
    T_ASSERT(pipe_src_valid(&tp));
    // one add more: the add at depth limit + 1 gets a temporary, the
    // next statement starts from it
    T_EQ_CSTR(pipe_run(&tp, add_chain_src(_SKCC_TG_MAX_EXPR_DEPTH + 1), bits, PIPE_BACKEND), "");
    for (int i = 0; i < _SKCC_COUNTOF(slangs); i++) {
        _skcc_str_t s = pipe_source(&tp, slangs[i], "vs");
        const char* two = (slangs[i] == _SKCC_SLANG_WGSL) ? "+ 1.0f + 1.0f" : "+ 1.0 + 1.0";
        T_EQ_INT(count_lines_with(s, "+ 1.0"), 2);
        T_EQ_INT(count_lines_with(s, two), 1);
        const char* t = first_temp_with(s, two);
        T_ASSERT(t[0] == '_');
        char expect[64];
        snprintf(expect, sizeof(expect), "= %s + 1.0", t);
        T_ASSERT(textgen_has(s, expect));
    }
    T_HAS(pipe_source(&tp, _SKCC_SLANG_GLSL410, "vs"), "    float _");
    T_HAS(pipe_source(&tp, _SKCC_SLANG_HLSL5, "vs"), "    float _");
    T_HAS(pipe_source(&tp, _SKCC_SLANG_METAL_MACOS, "vs"), "    float _");
    T_HAS(pipe_source(&tp, _SKCC_SLANG_WGSL, "vs"), "    var _");
    T_ASSERT(pipe_src_valid(&tp));
}

// a call chain of n functions, each one if level deeper after inlining
static const char* if_chain_src(int n) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nin float a;\nfloat f0(float x) { return x * 1.5; }\n");
    for (int i = 1; i < n; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { float r = x; if (x > 0.0) { r = f%d(x) + 1.0; } return r; }\n", i, i - 1);
    }
    _skcc_sb_printf(&sb, "void main() { gl_Position = vec4(f%d(a)); }\n", n - 1);
    _skcc_sb_puts(&sb, "@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

// a call chain of n functions with an early return in an if
static const char* ret_chain_src(int n) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nin float a;\nfloat f0(float x) { return x * 1.5; }\n");
    for (int i = 1; i < n; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { if (x > 0.0) { return f%d(x) + 1.0; } return 0.0; }\n", i, i - 1);
    }
    _skcc_sb_printf(&sb, "void main() { gl_Position = vec4(f%d(a)); }\n", n - 1);
    _skcc_sb_puts(&sb, "@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

TEST(textgen_nesting_limit) {
    tp.no_opt = false;
    // the function body and n - 1 nested if bodies
    T_EQ_CSTR(pipe_run(&tp, if_chain_src(_SKCC_TG_MAX_NESTING), _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND), "");
    // one error at the definition of the function with the inlined code ('main', line n + 3)
    T_EQ_CSTR(pipe_run(&tp, if_chain_src(_SKCC_TG_MAX_NESTING + 1), _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND),
        "control flow nesting is too deep in function 'main' (more than 256 nested statement bodies, inlined calls included)");
    T_EQ_INT(tp.diag.num_errors, 1);
    T_EQ_INT(tp.diag.msgs.items[0].loc.line, _SKCC_TG_MAX_NESTING + 4);
    // loops and switches: early returns in inlined functions become loops
    T_EQ_CSTR(pipe_run(&tp, ret_chain_src(_SKCC_TG_MAX_SCOPES), _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND), "");
    T_EQ_CSTR(pipe_run(&tp, ret_chain_src(_SKCC_TG_MAX_SCOPES + 2), _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL5), PIPE_BACKEND),
        "control flow nesting is too deep in function 'main' (more than 64 nested loops and switches, inlined calls included)");
    T_EQ_INT(tp.diag.num_errors, 1);
    T_EQ_INT(tp.diag.msgs.items[0].loc.line, _SKCC_TG_MAX_SCOPES + 2 + 3);
    // SPIR-V output has no walker
    T_EQ_CSTR(pipe_run(&tp, if_chain_src(_SKCC_TG_MAX_NESTING + 1), _SKCC_SLANG_BIT(_SKCC_SLANG_SPIRV_VK), PIPE_BACKEND), "");
}

TEST(textgen_unused_values) {
    // aggregate constants only when written by name (not the nested ones in the
    // initializer of the array), also as the initializer of a private variable;
    // an unused atomic result is a statement, not a temporary
    tp.no_opt = false;
    const uint32_t bits = _SKCC_SLANG_BIT(_SKCC_SLANG_METAL_MACOS) | _SKCC_SLANG_BIT(_SKCC_SLANG_METAL_IOS) | _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL5) |
        _SKCC_SLANG_BIT(_SKCC_SLANG_WGSL) | _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL430);
    T_EQ_CSTR(pipe_run(&tp,
        "@cs cs\nlayout(local_size_x=64) in;\n"
        "struct vtx { vec3 pos; vec4 color; };\nstruct cnt { uint count; uint total; };\n"
        "layout(binding=0) buffer out_buf { vtx v[]; };\nlayout(binding=1) buffer cnt_buf { cnt c[]; };\n"
        "const vtx init[2] = vtx[](vtx(vec3(-1.0), vec4(1.0, 0.0, 0.0, 1.0)), vtx(vec3(1.0), vec4(0.0, 1.0, 0.0, 1.0)));\n"
        "vec2 offs[2] = vec2[](vec2(0.5, 1.0), vec2(2.0, 4.0));\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    offs[1].x += 1.0;\n"
        "    v[i] = init[i % 2u];\n"
        "    v[i].pos.xy += offs[i % 2u];\n"
        "    atomicAdd(c[0].count, 1u);\n"
        "    uint old = atomicMax(c[0].total, i);\n"
        "    v[i].pos.z = float(old);\n"
        "}\n@end\n@program p cs\n", bits, PIPE_BACKEND), "");
    _skcc_str_t msl = pipe_source(&tp, _SKCC_SLANG_METAL_MACOS, "cs");
    T_EQ_INT(count_lines_with(msl, "constant "), 2);
    T_ASSERT(textgen_has(msl, "[2] = { { float3(-1.0, -1.0, -1.0), "));
    T_ASSERT(textgen_has(msl, "[2] = { float2(0.5, 1.0), float2(2.0, 4.0) };"));
    T_ASSERT(textgen_has(msl, "    atomic_fetch_add_explicit((device atomic_uint*)&"));
    T_ASSERT(textgen_has(msl, " = atomic_fetch_max_explicit((device atomic_uint*)&"));
    _skcc_str_t hlsl = pipe_source(&tp, _SKCC_SLANG_HLSL5, "cs");
    T_EQ_INT(count_lines_with(hlsl, "static const "), 2);
    _skcc_str_t wgsl = pipe_source(&tp, _SKCC_SLANG_WGSL, "cs");
    T_EQ_INT(count_lines_with(wgsl, "const _"), 2);
    T_ASSERT(textgen_has(wgsl, "var<private> offs : array<vec2f, 2> = _"));
    T_ASSERT(textgen_has(wgsl, "    atomicAdd(&"));
    T_ASSERT(textgen_has(wgsl, " = atomicMax(&"));
    T_ASSERT(textgen_has(pipe_source(&tp, _SKCC_SLANG_GLSL430, "cs"), "    atomicAdd("));
    // xcrun metal: unused variables are errors (pipe.c)
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(textgen_assign_array) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    _skcc_spv_init(&m, t_arena());
    uint32_t f = _skcc_spv_type_float(&m, 32);
    uint32_t a3 = _skcc_spv_type(&m, _SKCC_SPV_OP_TYPE_ARRAY, (uint32_t[]){ f, _skcc_spv_const_uint(&m, 3) }, 2);
    uint32_t a23 = _skcc_spv_type(&m, _SKCC_SPV_OP_TYPE_ARRAY, (uint32_t[]){ a3, _skcc_spv_const_uint(&m, 2) }, 2);
    init_tg(&g, &m, &sb, &d);
    // plain assignment without array_copy
    _skcc_tg_assign(&g, _SKCC_STR("a"), a23, _SKCC_STR("b"));
    g.opts.array_copy = true;
    _skcc_tg_assign(&g, _SKCC_STR("x"), f, _SKCC_STR("y"));
    _skcc_tg_assign(&g, _SKCC_STR("a"), a23, _SKCC_STR("b"));
    T_ASSERT(textgen_has(_skcc_sb_str(&sb), "a = b;\n"));
    T_ASSERT(textgen_has(_skcc_sb_str(&sb), "x = y;\n"));
    T_ASSERT(textgen_has(_skcc_sb_str(&sb), "for (int _i0 = 0; _i0 < 2; _i0++) { for (int _i1 = 0; _i1 < 3; _i1++) { a[_i0][_i1] = b[_i0][_i1]; } }\n"));
}

TEST(textgen_literals) {
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    _skcc_spv_init(&m, t_arena());
    const _skcc_spv_inst_t* f32 = _skcc_spv_def(&m, _skcc_spv_type_float(&m, 32));
    const _skcc_spv_inst_t* i32 = _skcc_spv_def(&m, _skcc_spv_type_int(&m, true));
    const _skcc_spv_inst_t* u32 = _skcc_spv_def(&m, _skcc_spv_type_int(&m, false));
    init_tg(&g, &m, &sb, &d);
    g.opts.target = "test";
    static const _skcc_tg_lits_t c_like = { "", "", "(-2147483647 - 1)", "asfloat", false, NULL, false };
    static const _skcc_tg_lits_t wgsl = { "f", "i", "i32(-2147483648)", "bitcast<f32>", false, NULL, false };
    float one = 1.5f, nan_v = NAN;
    uint32_t w;
    memcpy(&w, &one, 4);
    T_EQ_CSTR(_skcc_tg_scalar_const(&g, f32, &w, &c_like).s, "1.5");
    T_EQ_CSTR(_skcc_tg_scalar_const(&g, f32, &w, &wgsl).s, "1.5f");
    memcpy(&w, &nan_v, 4);
    T_ASSERT(_skcc_str_starts_with(_skcc_tg_scalar_const(&g, f32, &w, &wgsl).s, _SKCC_STR("bitcast<f32>(0x")));
    uint32_t imin = 0x80000000u, neg = (uint32_t)-7, u = 7;
    T_EQ_CSTR(_skcc_tg_scalar_const(&g, i32, &imin, &c_like).s, "(-2147483647 - 1)");
    T_EQ_CSTR(_skcc_tg_scalar_const(&g, i32, &imin, &wgsl).s, "i32(-2147483648)");
    _skcc_tg_expr_t e = _skcc_tg_scalar_const(&g, i32, &neg, &wgsl);
    T_EQ_CSTR(e.s, "-7i");
    T_EQ_INT(e.prec, _SKCC_TG_PREC_UNARY);
    T_EQ_CSTR(_skcc_tg_scalar_const(&g, u32, &u, &wgsl).s, "7u");
}

TEST(textgen_tables) {
    // GLSL.std.450 names per target
    const _skcc_tg_ext_func_t* f = _skcc_tg_ext_func(_SKCC_SPV_GLSL_INVERSE_SQRT);
    T_ASSERT(f);
    T_EQ_CSTR(_skcc_str_from_cstr(f->name[_SKCC_TG_LANG_GLSL]), "inversesqrt");
    T_EQ_CSTR(_skcc_str_from_cstr(f->name[_SKCC_TG_LANG_HLSL]), "rsqrt");
    T_EQ_CSTR(_skcc_str_from_cstr(f->name[_SKCC_TG_LANG_WGSL]), "inverseSqrt");
    T_EQ_INT(_skcc_tg_ext_func(_SKCC_SPV_GLSL_LDEXP)->core, 400);
    T_ASSERT(_skcc_tg_ext_func(_SKCC_SPV_GLSL_MATRIX_INVERSE)->name[_SKCC_TG_LANG_MSL] == 0);
    // atomic names in table order
    static const char* const names[8] = { "x", "cx", "add", "min", "max", "and", "or", "xor" };
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_tg_atomic_name(_SKCC_SPV_OP_ATOMIC_U_MIN, names)), "min");
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_tg_atomic_name(_SKCC_SPV_OP_ATOMIC_COMPARE_EXCHANGE, names)), "cx");
    T_ASSERT(_skcc_tg_atomic_name(_SKCC_SPV_OP_LOAD, names) == 0);
    // template substitution
    _skcc_tg_t g;
    _skcc_spv_module_t m;
    _skcc_strbuf_t sb;
    _skcc_diag_t d;
    _skcc_spv_init(&m, t_arena());
    init_tg(&g, &m, &sb, &d);
    T_EQ_CSTR(_skcc_tg_subst(&g, "@($ > 0)", _SKCC_STR("v"), _SKCC_STR("int")), "int(v > 0)");
}

void suite_back_textgen(void) {
    RUN(textgen_unique);
    RUN(textgen_sorted_has);
    RUN(textgen_error_once);
    RUN(textgen_float_literal);
    RUN(textgen_switch_case_to_merge);
    RUN(textgen_loops);
    RUN(textgen_forwarding);
    RUN(textgen_member_names);
    RUN(textgen_name_index);
    RUN(textgen_used_names);
    RUN(textgen_expr_depth);
    RUN(textgen_nesting_limit);
    RUN(textgen_unused_values);
    RUN(textgen_assign_array);
    RUN(textgen_literals);
    RUN(textgen_tables);
}

// unity build: macros are local to this file
#undef T_HAS
#undef T_HAS_NOT
