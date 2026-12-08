// LLM maintained
// Optimizer pass order tests, see .claude/spec/05-optimizer.md.
#include "test.h"
#include "pipe.h"
#include "opt/opt.h"

static pipe_t p;

TEST(opt_one_function) {
    p.no_opt = true;
    T_EQ_CSTR(pipe_run(&p,
        "@vs vs\n"
        "float a(float x) { return x * 2.0; }\n"
        "vec4 b(float x) { if (x > 1.0) { return vec4(a(x)); } return vec4(0.0); }\n"
        "void main() { gl_Position = b(float(gl_VertexIndex)); }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
        SLANG_BIT(SLANG_GLSL410), PIPE_REFLECT), "");
    p.no_opt = false;
    spv_module_t* m = pipe_module(&p, "vs");
    T_EQ_INT(pipe_count_funcs(m), 3);
    opt_run(m);
    T_EQ_INT(pipe_count_funcs(m), 1);
    T_EQ_INT(pipe_count_op(m, SPV_OP_FUNCTION_CALL), 0);
    T_ASSERT(pipe_spirv_valid(m));
    // a second run changes nothing that matters
    opt_run(m);
    T_ASSERT(pipe_spirv_valid(m));
}

void suite_opt_opt(void) {
    RUN(opt_one_function);
}
