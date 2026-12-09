// LLM maintained
// --bytecode tests (Metal on macOS), see doc/spec/07-backends.md.
// Skipped when the Metal tools do not run.
#include "test.h"
#include "pipe.h"
#include "out/clang.h"
#include "out/bare.h"
#include <stdlib.h>
#include <string.h>


#define BC_OUT SKCC_TEST_DIR "/../.fibs/skcc-bytecode-test"
#define BC_TMP SKCC_TEST_DIR "/../.fibs"

static const char* bytecode_src =
    "@module tc\n"
    "@vs vs\n"
    "in vec4 pos;\n"
    "void main() { gl_Position = pos; }\n"
    "@end\n"
    "@fs fs\n"
    "out vec4 frag_color;\n"
    "void main() { frag_color = vec4(1.0); }\n"
    "@end\n"
    "@program prog vs fs\n";

static const uint32_t bytecode_slangs = _SKCC_SLANG_BIT(_SKCC_SLANG_METAL_MACOS) | _SKCC_SLANG_BIT(_SKCC_SLANG_METAL_SIM);

static _skcc_str_t bc(const _skcc_str_t* b, _skcc_slang_t sl, int snippet) {
    return b[(int)sl * tp.num_snippets + snippet];
}

// runs back_bytecode, false when the Metal tools do not run (test skipped)
static bool run_bytecode(_skcc_str_t* b, out_desc_t* d, bool* ok) {
    *ok = back_bytecode(b, t_arena(), &tp.diag, &tp.input, d->slangs, tp.sources, d->output_path, _SKCC_STR(BC_TMP));
    return !pipe_has_warning(&tp, "failed to run Metal tool");
}

TEST(bytecode_metal) {
    T_EQ_CSTR(pipe_run(&tp, bytecode_src, bytecode_slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&tp, bytecode_slangs, BC_OUT);
    _skcc_str_t* b = _SKCC_ARENA_NEW_N(t_arena(), _skcc_str_t, _SKCC_SLANG_NUM * tp.num_snippets);
    bool ok;
    if (!run_bytecode(b, &d, &ok)) {
        return;
    }
    T_ASSERT(ok);
    T_EQ_INT(tp.diag.num_errors, 0);
#if defined(__APPLE__)
    T_ASSERT(_skcc_str_starts_with(bc(b, _SKCC_SLANG_METAL_MACOS, 0), _SKCC_STR("MTLB")));
    T_ASSERT(_skcc_str_starts_with(bc(b, _SKCC_SLANG_METAL_MACOS, 1), _SKCC_STR("MTLB")));
#endif
    T_EQ_INT(bc(b, _SKCC_SLANG_METAL_SIM, 0).len, 0);
    d.bytecode = b;
    _skcc_str_t h = out_clang(t_arena(), &d);
#if defined(__APPLE__)
    T_ASSERT(pipe_has(h, "static const uint8_t tc_vs_bytecode_metal_macos["));
    T_ASSERT(pipe_has(h, "desc.vertex_func.bytecode.ptr = tc_vs_bytecode_metal_macos;"));
    T_ASSERT(pipe_has(h, "desc.fragment_func.bytecode.ptr = tc_fs_bytecode_metal_macos;"));
#endif
    T_ASSERT(pipe_has(h, "desc.vertex_func.source = (const char*)tc_vs_source_metal_sim;"));
    T_ASSERT(out_bare(t_arena(), &tp.diag, &d));
    _skcc_str_t lib;
#if defined(__APPLE__)
    T_ASSERT(fs_read_file(t_arena(), _SKCC_STR(BC_OUT "_tc_prog_metal_macos_vertex.metallib"), &lib));
    T_EQ_INT(lib.len, bc(b, _SKCC_SLANG_METAL_MACOS, 0).len);
#endif
    T_ASSERT(fs_read_file(t_arena(), _SKCC_STR(BC_OUT "_tc_prog_metal_sim_vertex.metal"), &lib));
}

TEST(bytecode_error_lines) {
    static const struct { const char* line; const char* msg; } cases[] = {
        { "/tmp/a.metal:3:10: error: use of undeclared identifier 'x'", "use of undeclared identifier 'x'" },
        { "/tmp/a.metal:1:10: fatal error: 'b.h' file not found", "'b.h' file not found" },
        { "C:\\a.hlsl(12,5-9): error X3004: undeclared identifier 'x'", "undeclared identifier 'x'" },
        { "/tmp/a.metal:3:10: warning: unused variable 'y'", "" },
        { "xcrun: error: unable to find utility \"metal\", not a developer tool or in PATH", "" },
        { "", "" },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        T_EQ_CSTR(bytecode_error_msg(_skcc_str_from_cstr(cases[i].line)), cases[i].msg);
    }
}

// a compile error of the Metal compiler becomes an skcc error
TEST(bytecode_metal_error) {
    T_EQ_CSTR(pipe_run(&tp, bytecode_src, bytecode_slangs, PIPE_BACKEND), "");
    tp.sources[_SKCC_SLANG_METAL_MACOS * tp.num_snippets + 0] = _SKCC_STR("vertex float4 main0() { return undeclared; }\n");
    out_desc_t d = pipe_out_desc(&tp, bytecode_slangs, BC_OUT);
    _skcc_str_t* b = _SKCC_ARENA_NEW_N(t_arena(), _skcc_str_t, _SKCC_SLANG_NUM * tp.num_snippets);
    bool ok;
    if (!run_bytecode(b, &d, &ok)) {
        return;
    }
#if defined(__APPLE__)
    T_ASSERT(!ok);
    T_EQ_INT(tp.diag.num_errors, 1);
    const _skcc_diag_msg_t* m = &tp.diag.msgs.items[tp.diag.msgs.len - 1];
    T_ASSERT(m->kind == _SKCC_DIAG_ERROR);
    T_ASSERT(pipe_has(m->msg, "metal: use of undeclared identifier 'undeclared'"));
#else
    T_ASSERT(ok);
#endif
}

// the Metal tools do not run: one warning per slang, source code
TEST(bytecode_no_tool) {
#if defined(__APPLE__)
    T_EQ_CSTR(pipe_run(&tp, bytecode_src, bytecode_slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&tp, bytecode_slangs, BC_OUT);
    _skcc_str_t* b = _SKCC_ARENA_NEW_N(t_arena(), _skcc_str_t, _SKCC_SLANG_NUM * tp.num_snippets);
    const char* path = getenv("PATH");
    _skcc_str_t saved = _skcc_str_dup(t_arena(), _skcc_str_from_cstr(path ? path : ""));
    setenv("PATH", "/nonexistent", 1);
    bool ok = back_bytecode(b, t_arena(), &tp.diag, &tp.input, d.slangs, tp.sources, d.output_path, _SKCC_STR(BC_TMP));
    setenv("PATH", _skcc_str_cstr(t_arena(), saved), 1);
    T_ASSERT(ok);
    int n = 0;
    for (int i = 0; i < tp.diag.msgs.len; i++) {
        n += (tp.diag.msgs.items[i].kind == _SKCC_DIAG_WARNING) && pipe_has(tp.diag.msgs.items[i].msg, "failed to run Metal tool");
    }
    T_EQ_INT(n, 1);
    T_EQ_INT(bc(b, _SKCC_SLANG_METAL_MACOS, 0).len, 0);
    T_EQ_INT(bc(b, _SKCC_SLANG_METAL_MACOS, 1).len, 0);
#endif
}

void suite_driver_bytecode(void) {
    RUN(bytecode_error_lines);
    RUN(bytecode_metal);
    RUN(bytecode_metal_error);
    RUN(bytecode_no_tool);
}

// unity build: macros are local to this file
#undef BC_OUT
#undef BC_TMP
