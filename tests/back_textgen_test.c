// LLM maintained
// Shared text backend tests (names, literals, control flow walker),
// see doc/spec/07-backends.md (Shared rules). The walker runs through
// the GLSL backend, the only backend with all hooks.
#include "test.h"
#include "pipe.h"
#include "back/textgen.h"
#include "back/glsl.h"
#include <string.h>
#include <math.h>

static pipe_t p;

static bool reserved(str_t s) {
    return str_eq(s, STR("input"));
}

static void init(tg_t* g, spv_module_t* m, strbuf_t* sb, diag_t* d) {
    static const tg_hooks_t hooks = { .reserved = reserved };
    spv_init(m, t_arena());
    sb_init(sb, t_arena());
    diag_init(d, t_arena());
    tg_init(g, t_arena(), d, (src_loc_t){ 0, 0, 0 }, m, sb, &hooks, 0);
}

TEST(textgen_unique) {
    tg_t g;
    spv_module_t m;
    strbuf_t sb;
    diag_t d;
    init(&g, &m, &sb, &d);
    T_EQ_CSTR(tg_unique(&g, STR("a__b"), 1), "a_b");
    T_EQ_CSTR(tg_unique(&g, STR("gl_x"), 2), "gl_x_");
    T_EQ_CSTR(tg_unique(&g, STR("_12"), 3), "_12_");
    T_EQ_CSTR(tg_unique(&g, STR("input"), 4), "input_");
    T_EQ_CSTR(tg_unique(&g, STR("x"), 5), "x");
    T_EQ_CSTR(tg_unique(&g, STR("x"), 6), "x_6");
    T_EQ_CSTR(tg_unique(&g, STR("y_"), 7), "y_");
    T_EQ_CSTR(tg_unique(&g, STR("y_"), 8), "y_8");
    T_EQ_CSTR(tg_unique(&g, STR("y__"), 9), "y_9");
}

TEST(textgen_float_literal) {
    tg_t g;
    spv_module_t m;
    strbuf_t sb;
    diag_t d;
    init(&g, &m, &sb, &d);
    T_EQ_CSTR(tg_float_literal(&g, 1.0f), "1.0");
    T_EQ_CSTR(tg_float_literal(&g, -2.0f), "-2.0");
    T_EQ_CSTR(tg_float_literal(&g, 0.5f), "0.5");
    T_EQ_CSTR(tg_float_literal(&g, 0.1f), "0.1");
    T_EQ_CSTR(tg_float_literal(&g, 0.47942555f), "0.47942555");
    T_EQ_CSTR(tg_float_literal(&g, 10.0f), "10.0");
    T_EQ_CSTR(tg_float_literal(&g, 1e10f), "1e+10");
    T_EQ_CSTR(tg_float_literal(&g, 0.00001f), "1e-05");
    volatile float zero = 0.0f;    // MSVC rejects a constant division by zero
    T_EQ_CSTR(tg_float_literal(&g, 1.0f / zero), "(1.0 / 0.0)");
}

static str_t gen_fs(const char* fs_body) {
    char src[2048];
    snprintf(src, sizeof(src),
        "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"
        "@fs fs\nflat in int mode;\nout vec4 c;\nvoid main() {\n%s}\n@end\n@program p vs fs\n", fs_body);
    char* s = (char*)arena_alloc(t_arena(), strlen(src) + 1);
    memcpy(s, src, strlen(src) + 1);
    // the walker and forwarding of textgen, without optimizer changes
    p.no_opt = true;
    return pipe_run(&p, s, SLANG_BIT(SLANG_GLSL410), PIPE_BACKEND);
}

static bool has(str_t s, const char* text) {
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
    if (!has(s, text)) { test_failf(__FILE__, __LINE__, "'%s' not found in:\n%.*s", text, STR_ARG(s)); return; } \
} while (0)

#define T_HAS_NOT(s, text) do { \
    test_state.num_checks++; \
    if (has(s, text)) { test_failf(__FILE__, __LINE__, "'%s' found in:\n%.*s", text, STR_ARG(s)); return; } \
} while (0)

static spv_inst_t* find_op(spv_module_t* m, uint16_t op) {
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (spv_inst_t* i = b->insts.first; i; i = i->next) {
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
    int fs = input_find_snippet(&p.input, STR("fs"));
    spv_module_t* m = &p.mods[fs];
    spv_inst_t* sw = find_op(m, SPV_OP_SWITCH);
    spv_inst_t* sm = find_op(m, SPV_OP_SELECTION_MERGE);
    T_ASSERT(sw && sm && (sw->num_ops == 4));
    sw->ops[3] = sm->ops[0];
    str_t out = { 0 };
    T_ASSERT(glsl_gen(&out, t_arena(), &p.diag, p.input.snippets.items[fs].loc, m, &p.stages[fs], SLANG_GLSL410, 0));
    T_HAS(out, "        case 1:\n        {\n            break;\n        }\n");
    T_HAS(out, "default:");
}

TEST(textgen_loops) {
    T_EQ_CSTR(gen_fs(
        "    float acc = 0.0;\n"
        "    int i = 0;\n"
        "    while (i < mode) { acc += 1.0; i++; }\n"
        "    do { acc *= 0.5; i--; } while (i > 0);\n"
        "    for (int k = 0; k < 4; k++) { if (k == mode) { break; } if (k == 1) { continue; } acc += 2.0; }\n"
        "    c = vec4(acc);\n"), "");
    str_t s = pipe_source(&p, SLANG_GLSL410, "fs");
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
    str_t s = pipe_source(&p, SLANG_GLSL410, "fs");
    T_HAS(s, "b = a * 2.0 + 1.0;");
    T_HAS(s, "a = 5.0;");
    T_HAS_NOT(s, "return;");
}

static void init_tg(tg_t* g, spv_module_t* m, strbuf_t* sb, diag_t* d) {
    static const tg_hooks_t hooks = { .reserved = reserved };
    sb_init(sb, t_arena());
    diag_init(d, t_arena());
    tg_init(g, t_arena(), d, (src_loc_t){ 0, 0, 0 }, m, sb, &hooks, 0);
}

TEST(textgen_member_names) {
    tg_t g;
    spv_module_t m;
    strbuf_t sb;
    diag_t d;
    spv_init(&m, t_arena());
    uint32_t f = spv_type_float(&m, 32);
    uint32_t st = spv_type_distinct(&m, SPV_OP_TYPE_STRUCT, (uint32_t[]){ f, f }, 2);
    spv_member_name(&m, st, 0, STR("input"));
    init_tg(&g, &m, &sb, &d);
    // reserved member names get a '_', unless the target keeps member names (GLSL)
    T_EQ_CSTR(tg_member_name(&g, st, 0), "input_");
    T_EQ_CSTR(tg_member_name(&g, st, 1), "_m1");
    g.keep_member_names = true;
    T_EQ_CSTR(tg_member_name(&g, st, 0), "input");
}

TEST(textgen_assign_array) {
    tg_t g;
    spv_module_t m;
    strbuf_t sb;
    diag_t d;
    spv_init(&m, t_arena());
    uint32_t f = spv_type_float(&m, 32);
    uint32_t a3 = spv_type(&m, SPV_OP_TYPE_ARRAY, (uint32_t[]){ f, spv_const_uint(&m, 3) }, 2);
    uint32_t a23 = spv_type(&m, SPV_OP_TYPE_ARRAY, (uint32_t[]){ a3, spv_const_uint(&m, 2) }, 2);
    init_tg(&g, &m, &sb, &d);
    // plain assignment without array_copy
    tg_assign(&g, STR("a"), a23, STR("b"));
    g.array_copy = true;
    tg_assign(&g, STR("x"), f, STR("y"));
    tg_assign(&g, STR("a"), a23, STR("b"));
    T_ASSERT(has(sb_str(&sb), "a = b;\n"));
    T_ASSERT(has(sb_str(&sb), "x = y;\n"));
    T_ASSERT(has(sb_str(&sb), "for (int _i0 = 0; _i0 < 2; _i0++) { for (int _i1 = 0; _i1 < 3; _i1++) { a[_i0][_i1] = b[_i0][_i1]; } }\n"));
}

TEST(textgen_literals) {
    tg_t g;
    spv_module_t m;
    strbuf_t sb;
    diag_t d;
    spv_init(&m, t_arena());
    const spv_inst_t* f32 = spv_def(&m, spv_type_float(&m, 32));
    const spv_inst_t* i32 = spv_def(&m, spv_type_int(&m, true));
    const spv_inst_t* u32 = spv_def(&m, spv_type_int(&m, false));
    init_tg(&g, &m, &sb, &d);
    g.target = "test";
    static const tg_lits_t c_like = { "", "", "(-2147483647 - 1)", "asfloat", false };
    static const tg_lits_t wgsl = { "f", "i", "i32(-2147483648)", "bitcast<f32>", false };
    float one = 1.5f, nan_v = NAN;
    uint32_t w;
    memcpy(&w, &one, 4);
    T_EQ_CSTR(tg_scalar_const(&g, f32, &w, &c_like).s, "1.5");
    T_EQ_CSTR(tg_scalar_const(&g, f32, &w, &wgsl).s, "1.5f");
    memcpy(&w, &nan_v, 4);
    T_ASSERT(str_starts_with(tg_scalar_const(&g, f32, &w, &wgsl).s, STR("bitcast<f32>(0x")));
    uint32_t imin = 0x80000000u, neg = (uint32_t)-7, u = 7;
    T_EQ_CSTR(tg_scalar_const(&g, i32, &imin, &c_like).s, "(-2147483647 - 1)");
    T_EQ_CSTR(tg_scalar_const(&g, i32, &imin, &wgsl).s, "i32(-2147483648)");
    tg_expr_t e = tg_scalar_const(&g, i32, &neg, &wgsl);
    T_EQ_CSTR(e.s, "-7i");
    T_EQ_INT(e.prec, TG_PREC_UNARY);
    T_EQ_CSTR(tg_scalar_const(&g, u32, &u, &wgsl).s, "7u");
}

TEST(textgen_tables) {
    // GLSL.std.450 names per target
    const tg_ext_func_t* f = tg_ext_func(SPV_GLSL_INVERSE_SQRT);
    T_ASSERT(f);
    T_EQ_CSTR(str_from_cstr(f->name[TG_LANG_GLSL]), "inversesqrt");
    T_EQ_CSTR(str_from_cstr(f->name[TG_LANG_HLSL]), "rsqrt");
    T_EQ_CSTR(str_from_cstr(f->name[TG_LANG_WGSL]), "inverseSqrt");
    T_EQ_INT(tg_ext_func(SPV_GLSL_LDEXP)->core, 400);
    T_ASSERT(tg_ext_func(SPV_GLSL_MATRIX_INVERSE)->name[TG_LANG_MSL] == 0);
    // atomic names in table order
    static const char* const names[8] = { "x", "cx", "add", "min", "max", "and", "or", "xor" };
    T_EQ_CSTR(str_from_cstr(tg_atomic_name(SPV_OP_ATOMIC_U_MIN, names)), "min");
    T_EQ_CSTR(str_from_cstr(tg_atomic_name(SPV_OP_ATOMIC_COMPARE_EXCHANGE, names)), "cx");
    T_ASSERT(tg_atomic_name(SPV_OP_LOAD, names) == 0);
    // template substitution
    tg_t g;
    spv_module_t m;
    strbuf_t sb;
    diag_t d;
    spv_init(&m, t_arena());
    init_tg(&g, &m, &sb, &d);
    T_EQ_CSTR(tg_subst(&g, "@($ > 0)", STR("v"), STR("int")), "int(v > 0)");
}

void suite_back_textgen(void) {
    RUN(textgen_unique);
    RUN(textgen_float_literal);
    RUN(textgen_switch_case_to_merge);
    RUN(textgen_loops);
    RUN(textgen_forwarding);
    RUN(textgen_member_names);
    RUN(textgen_assign_array);
    RUN(textgen_literals);
    RUN(textgen_tables);
}
