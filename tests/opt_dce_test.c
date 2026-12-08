// LLM maintained
// Dead code elimination tests, see doc/spec/05-optimizer.md (opt/dce).
#include "test.h"
#include "pipe.h"
#include "opt/dce.h"
#include "opt/inline.h"
#include <stdio.h>
#include <string.h>

static pipe_t p;

#define VS "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"

// lowered fragment module (no optimizer); "" on success
static str_t lower_fs(const char* decls, const char* body) {
    char buf[4096];
    snprintf(buf, sizeof(buf), VS "@fs fs\nflat in int mode;\nout vec4 c;\n%s\nvoid main() {\n%s}\n@end\n@program p vs fs\n", decls, body);
    char* src = (char*)arena_alloc(t_arena(), strlen(buf) + 1);
    memcpy(src, buf, strlen(buf) + 1);
    p.no_opt = true;
    str_t err = pipe_run(&p, src, SLANG_BIT(SLANG_GLSL410), PIPE_REFLECT);
    p.no_opt = false;
    return err;
}

static int count_name(const spv_module_t* m, const char* name) {
    int n = 0;
    for (const spv_inst_t* i = m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == SPV_OP_NAME) && (strncmp((const char*)&i->ops[1], name, strlen(name) + 1) == 0)) {
            n++;
        }
    }
    return n;
}

TEST(dce_dead_values) {
    T_EQ_CSTR(lower_fs("", "    float unused = sin(float(mode));\n    c = vec4(1.0);\n"), "");
    spv_module_t* m = pipe_module(&p, "fs");
    T_EQ_INT(pipe_count_op(m, SPV_OP_EXT_INST), 1);
    T_ASSERT(dce_run(m));
    // the variable is only written: it goes, then the values
    T_EQ_INT(pipe_count_op(m, SPV_OP_EXT_INST), 0);
    T_EQ_INT(pipe_count_op(m, SPV_OP_CONVERT_S_TO_F), 0);
    T_EQ_INT(count_name(m, "unused"), 0);
    T_ASSERT(pipe_spirv_valid(m));
    // nothing more to do
    T_ASSERT(!dce_run(m));
}

TEST(dce_functions) {
    T_EQ_CSTR(lower_fs("float f(float x) { return x + 1.0; }\n", "    c = vec4(f(float(mode)));\n"), "");
    spv_module_t* m = pipe_module(&p, "fs");
    T_EQ_INT(pipe_count_funcs(m), 2);
    inline_run(m);
    T_EQ_INT(pipe_count_funcs(m), 2);
    T_ASSERT(dce_run(m));
    T_EQ_INT(pipe_count_funcs(m), 1);
    T_EQ_INT(count_name(m, "f(f1;"), 0);
    T_EQ_INT(pipe_count_op(m, SPV_OP_TYPE_FUNCTION), 1);
    T_ASSERT(pipe_spirv_valid(m));
}

TEST(dce_globals) {
    // an unused uniform block and its types go, the unused input 'mode' stays
    T_EQ_CSTR(lower_fs(
        "layout(binding=0) uniform params { mat3 unused_m; };\n",
        "    c = vec4(1.0);\n"), "");
    spv_module_t* m = pipe_module(&p, "fs");
    T_EQ_INT(pipe_count_op(m, SPV_OP_TYPE_MATRIX), 1);
    dce_run(m);
    T_EQ_INT(pipe_count_op(m, SPV_OP_TYPE_MATRIX), 0);
    T_EQ_INT(count_name(m, "params"), 0);
    T_EQ_INT(count_name(m, "mode"), 1);
    T_EQ_INT(pipe_count_op(m, SPV_OP_MEMBER_DECORATE), 0);
    T_ASSERT(pipe_spirv_valid(m));
}

TEST(dce_unreachable_blocks) {
    // code after an inlined discard and a constant branch
    T_EQ_CSTR(lower_fs("",
        "    float r = 0.0;\n"
        "    for (;;) { if (mode > 2) { r = 1.0; break; } r += 1.0; }\n"
        "    c = vec4(r);\n"), "");
    spv_module_t* m = pipe_module(&p, "fs");
    // make the loop exit unconditional: the rest of the body is dead,
    // the continue block stays (it keeps only the back edge)
    for (spv_func_t* f = m->first_func; f; f = f->next) {
        for (spv_block_t* b = f->first; b; b = b->next) {
            spv_inst_t* t = spv_block_terminator(b);
            if (t && (t->op == SPV_OP_BRANCH_CONDITIONAL) && t->prev && (t->prev->op == SPV_OP_SELECTION_MERGE)) {
                spv_list_remove(&b->insts, t->prev);
                t->op = SPV_OP_BRANCH;
                t->num_ops = 1;
                t->ops[0] = t->ops[1];
            }
        }
    }
    SKCC_ASSERT(m->first_func);
    int blocks_before = 0, blocks_after = 0;
    for (const spv_block_t* b = m->first_func->first; b; b = b->next) {
        blocks_before++;
    }
    T_ASSERT(dce_run(m));
    for (const spv_block_t* b = m->first_func->first; b; b = b->next) {
        blocks_after++;
    }
    T_ASSERT(blocks_after < blocks_before);
    T_EQ_INT(pipe_count_op(m, SPV_OP_LOOP_MERGE), 1);
    T_ASSERT(pipe_spirv_valid(m));
}

void suite_opt_dce(void) {
    RUN(dce_dead_values);
    RUN(dce_functions);
    RUN(dce_globals);
    RUN(dce_unreachable_blocks);
}
