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

void suite_opt_opt(void) {
    RUN(opt_one_function);
}
