// LLM maintained
// Optimizer pass order tests, see doc/spec/05-optimizer.md.
#include "test.h"
#include "pipe.h"


TEST(opt_one_function) {
    tp.no_opt = true;
    T_EQ_CSTR(pipe_run(&tp,
        "@vs vs\n"
        "float a(float x) { return x * 2.0; }\n"
        "vec4 b(float x) { if (x > 1.0) { return vec4(a(x)); } return vec4(0.0); }\n"
        "void main() { gl_Position = b(float(gl_VertexIndex)); }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
        _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_REFLECT), "");
    tp.no_opt = false;
    _skcc_spv_module_t* m = pipe_module(&tp, "vs");
    T_EQ_INT(pipe_count_funcs(m), 3);
    _skcc_opt_run(m);
    T_EQ_INT(pipe_count_funcs(m), 1);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_FUNCTION_CALL), 0);
    T_ASSERT(pipe_spirv_valid(m));
    // a second run changes nothing that matters
    _skcc_opt_run(m);
    T_ASSERT(pipe_spirv_valid(m));
}

// a long call chain (each function calls the one before): lowering and the
// optimizer are linear in the number of functions (the unique constants of
// the folded chain use the map of spv_find_global())
TEST(opt_call_chain) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nfloat f0(float x) { return x * 1.5; }\n");
    const int n = 2000;
    for (int i = 1; i < n; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + 1.0; }\n", i, i - 1);
    }
    _skcc_sb_printf(&sb, "void main() { gl_Position = vec4(f%d(1.0)); }\n@end\n", n - 1);
    _skcc_sb_puts(&sb, "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    T_EQ_CSTR(pipe_run(&tp, _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb)), _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_BACKEND), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "vs");
    T_EQ_INT(pipe_count_funcs(m), 1);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_FUNCTION_CALL), 0);
    // folded to one constant: 1.5 + 1999
    T_ASSERT(pipe_has(pipe_source(&tp, _SKCC_SLANG_GLSL410, "vs"), "2000.5"));
}

void suite_opt_opt(void) {
    RUN(opt_one_function);
    RUN(opt_call_chain);
}
