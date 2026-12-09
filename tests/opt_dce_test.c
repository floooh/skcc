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

// lowered module of a source (no optimizer), "" on success
static _skcc_str_t lower_src(const char* src) {
    tp.no_opt = true;
    _skcc_str_t err = pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_REFLECT);
    tp.no_opt = false;
    return err;
}

// OpName of a function without the signature ("f(f1;" -> "f")
static _skcc_str_t func_name(const _skcc_spv_module_t* m, const _skcc_spv_func_t* f) {
    for (const _skcc_spv_inst_t* i = m->sections[_SKCC_SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_NAME) && (i->ops[0] == f->def->id)) {
            _skcc_str_t s = _skcc_spv_get_str(t_arena(), i->ops, i->num_ops, 1);
            int n = 0;
            while ((n < s.len) && (s.ptr[n] != '(')) {
                n++;
            }
            return (_skcc_str_t){ .ptr = s.ptr, .len = n };
        }
    }
    return _SKCC_STR("?");
}

// names of the functions in module order
static _skcc_str_t func_names(const _skcc_spv_module_t* m) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (const _skcc_spv_func_t* f = m->first_func; f; f = f->next) {
        _skcc_str_t s = func_name(m, f);
        _skcc_sb_printf(&sb, "%s%.*s", (f == m->first_func) ? "" : " ", _SKCC_STR_ARG(s));
    }
    return _skcc_sb_str(&sb);
}

// makes the function with a name the entry point (to test the live set)
static void set_entry(_skcc_spv_module_t* m, const char* name) {
    for (const _skcc_spv_func_t* f = m->first_func; f; f = f->next) {
        if (_skcc_str_eq_cstr(func_name(m, f), name)) {
            m->sections[_SKCC_SPV_SEC_ENTRY_POINT].first->ops[1] = f->def->id;
            return;
        }
    }
    SKCC_ASSERT(false);
}

TEST(dce_live_functions) {
    // the functions that the entry point reaches stay: shared callees once,
    // the others go, the order stays
    T_EQ_CSTR(lower_fs(
        "float s(float x) { return x + 0.5; }\n"
        "float t(float x) { return x * 3.0; }\n"
        "float a(float x) { return s(x) + t(x); }\n"
        "float b(float x) { return s(x) * s(x + 1.0); }\n",
        "    c = vec4(a(float(mode)) + b(1.0));\n"), "");
    _skcc_spv_module_t* m = pipe_module(&tp, "fs");
    T_EQ_CSTR(func_names(m), "main a s t b");
    _skcc_dce_run(m);
    T_EQ_CSTR(func_names(m), "main a s t b");
    set_entry(m, "b");
    T_ASSERT(_skcc_dce_run(m));
    T_EQ_CSTR(func_names(m), "s b");
    // a long chain: no search per call, no recursion per call level
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, VS "@fs fs\nflat in int mode;\nout vec4 c;\nfloat f0(float x) { return x * 1.5; }\n");
    for (int i = 1; i < 1000; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + 1.0; }\n", i, i - 1);
    }
    _skcc_sb_puts(&sb, "void main() { c = vec4(f999(float(mode))); }\n@end\n@program p vs fs\n");
    T_EQ_CSTR(lower_src(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb))), "");
    m = pipe_module(&tp, "fs");
    T_EQ_INT(pipe_count_funcs(m), 1001);
    _skcc_dce_run(m);
    T_EQ_INT(pipe_count_funcs(m), 1001);
    set_entry(m, "f500");
    T_ASSERT(_skcc_dce_run(m));
    T_EQ_INT(pipe_count_funcs(m), 501);
    T_EQ_CSTR(func_name(m, m->first_func), "f500");
    T_EQ_CSTR(func_name(m, m->last_func), "f0");
}

void suite_opt_dce(void) {
    RUN(dce_dead_values);
    RUN(dce_functions);
    RUN(dce_globals);
    RUN(dce_unreachable_blocks);
    RUN(dce_many_blocks);
    RUN(dce_live_functions);
}

// unity build: macros are local to this file
#undef VS
