// LLM maintained
// Dead code elimination tests, see doc/spec/05-optimizer.md (opt/dce).
#include "test.h"
#include "pipe.h"
#include <stdio.h>
#include <string.h>


#define VS "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"

// lowered fragment module (no optimizer); "" on success
static _skcc_str_t lower_fs(const char* decls, const char* body) {
    char buf[4096];
    snprintf(buf, sizeof(buf), VS "@fs fs\nflat in int mode;\nout vec4 c;\n%s\nvoid main() {\n%s}\n@end\n@program p vs fs\n", decls, body);
    char* src = (char*)_skcc_arena_alloc(t_arena(), strlen(buf) + 1);
    memcpy(src, buf, strlen(buf) + 1);
    tp.no_opt = true;
    _skcc_str_t err = pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_REFLECT);
    tp.no_opt = false;
    return err;
}

static int count_name(const _skcc_spv_module_t* m, const char* name) {
    int n = 0;
    for (const _skcc_spv_inst_t* i = m->sections[_SKCC_SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_NAME) && _skcc_str_eq_cstr(_skcc_spv_get_str(t_arena(), i->ops, i->num_ops, 1), name)) {
            n++;
        }
    }
    return n;
}

TEST(dce_dead_values) {
    T_EQ_CSTR(lower_fs("", "    float unused = sin(float(mode));\n    c = vec4(1.0);\n"), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "fs");
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_EXT_INST), 1);
    T_ASSERT(_skcc_dce_run(m));
    // the variable is only written: it goes, then the values
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_EXT_INST), 0);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_CONVERT_S_TO_F), 0);
    T_EQ_INT(count_name(m, "unused"), 0);
    T_ASSERT(pipe_spirv_valid(m));
    // nothing more to do
    T_ASSERT(!_skcc_dce_run(m));
}

TEST(dce_functions) {
    T_EQ_CSTR(lower_fs("float f(float x) { return x + 1.0; }\n", "    c = vec4(f(float(mode)));\n"), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "fs");
    T_EQ_INT(pipe_count_funcs(m), 2);
    _skcc_inline_run(m);
    T_EQ_INT(pipe_count_funcs(m), 2);
    T_ASSERT(_skcc_dce_run(m));
    T_EQ_INT(pipe_count_funcs(m), 1);
    T_EQ_INT(count_name(m, "f(f1;"), 0);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_TYPE_FUNCTION), 1);
    T_ASSERT(pipe_spirv_valid(m));
}

TEST(dce_globals) {
    // an unused uniform block and its types go, the unused input 'mode' stays
    T_EQ_CSTR(lower_fs(
        "layout(binding=0) uniform params { mat3 unused_m; };\n",
        "    c = vec4(1.0);\n"), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "fs");
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_TYPE_MATRIX), 1);
    _skcc_dce_run(m);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_TYPE_MATRIX), 0);
    T_EQ_INT(count_name(m, "params"), 0);
    T_EQ_INT(count_name(m, "mode"), 1);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_MEMBER_DECORATE), 0);
    T_ASSERT(pipe_spirv_valid(m));
}

TEST(dce_unreachable_blocks) {
    // code after an inlined discard and a constant branch
    T_EQ_CSTR(lower_fs("",
        "    float r = 0.0;\n"
        "    for (;;) { if (mode > 2) { r = 1.0; break; } r += 1.0; }\n"
        "    c = vec4(r);\n"), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "fs");
    // make the loop exit unconditional: the rest of the body is dead,
    // the continue block stays (it keeps only the back edge)
    for (_skcc_spv_func_t* f = m->first_func; f; f = f->next) {
        for (_skcc_spv_block_t* b = f->first; b; b = b->next) {
            _skcc_spv_inst_t* t = _skcc_spv_block_terminator(b);
            if (t && (t->op == _SKCC_SPV_OP_BRANCH_CONDITIONAL) && t->prev && (t->prev->op == _SKCC_SPV_OP_SELECTION_MERGE)) {
                _skcc_spv_list_remove(&b->insts, t->prev);
                t->op = _SKCC_SPV_OP_BRANCH;
                t->num_ops = 1;
                t->ops[0] = t->ops[1];
            }
        }
    }
    SKCC_ASSERT(m->first_func);
    int blocks_before = 0, blocks_after = 0;
    for (const _skcc_spv_block_t* b = m->first_func->first; b; b = b->next) {
        blocks_before++;
    }
    T_ASSERT(_skcc_dce_run(m));
    for (const _skcc_spv_block_t* b = m->first_func->first; b; b = b->next) {
        blocks_after++;
    }
    T_ASSERT(blocks_after < blocks_before);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_LOOP_MERGE), 1);
    T_ASSERT(pipe_spirv_valid(m));
}

TEST(dce_many_blocks) {
    // 100 'if' blocks, every second one dead after fold (the reachability
    // walk uses a label table, branch targets come before and after)
    char body[8192];
    int len = snprintf(body, sizeof(body), "    float r = 0.0;\n");
    for (int i = 0; i < 100; i++) {
        len += snprintf(body + len, sizeof(body) - (size_t)len, (i & 1) ? "    if (off) { r += 1.0; }\n" : "    if (mode > %d) { r += 2.0; }\n", i);
    }
    snprintf(body + len, sizeof(body) - (size_t)len, "    c = vec4(r);\n");
    T_EQ_CSTR(lower_fs("const bool off = false;\n", body), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "fs");
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_SELECTION_MERGE), 100);
    _skcc_fold_run(m);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_SELECTION_MERGE), 50);
    T_ASSERT(_skcc_dce_run(m));
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_SELECTION_MERGE), 50);
    T_EQ_INT(pipe_count_op(m, _SKCC_SPV_OP_BRANCH_CONDITIONAL), 50);
    T_ASSERT(pipe_spirv_valid(m));
}

void suite_opt_dce(void) {
    RUN(dce_dead_values);
    RUN(dce_functions);
    RUN(dce_globals);
    RUN(dce_unreachable_blocks);
    RUN(dce_many_blocks);
}

// unity build: macros are local to this file
#undef VS
