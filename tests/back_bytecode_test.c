// LLM maintained
// --bytecode tests (Metal on macOS), see doc/spec/07-backends.md.
// Skipped when the Metal tools do not run.
#if defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L     // setenv
#endif
#include "test.h"
#include "pipe.h"
#include "back/bytecode.h"
#include "out/clang.h"
#include "out/bare.h"
#include "base/fs.h"
#include <stdlib.h>
#include <string.h>

static pipe_t p;

#define BC_OUT SKCC_TEST_DIR "/../.fibs/skcc-bytecode-test"
#define BC_TMP SKCC_TEST_DIR "/../.fibs"

static const char* src =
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

static const uint32_t slangs = SLANG_BIT(SLANG_METAL_MACOS) | SLANG_BIT(SLANG_METAL_SIM);

static str_t bc(const str_t* b, slang_t sl, int snippet) {
    return b[(int)sl * p.num_snippets + snippet];
}

// runs back_bytecode, false when the Metal tools do not run (test skipped)
static bool run_bytecode(str_t* b, out_desc_t* d, bool* ok) {
    *ok = back_bytecode(b, t_arena(), &p.diag, &p.input, d->slangs, p.sources, d->output_path, STR(BC_TMP));
    return !pipe_has_warning(&p, "failed to run Metal tool");
}

TEST(bytecode_metal) {
    T_EQ_CSTR(pipe_run(&p, src, slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&p, slangs, BC_OUT);
    str_t* b = ARENA_NEW_N(t_arena(), str_t, SLANG_NUM * p.num_snippets);
    bool ok;
    if (!run_bytecode(b, &d, &ok)) {
        return;
    }
    T_ASSERT(ok);
    T_EQ_INT(p.diag.num_errors, 0);
#if defined(__APPLE__)
    T_ASSERT(str_starts_with(bc(b, SLANG_METAL_MACOS, 0), STR("MTLB")));
    T_ASSERT(str_starts_with(bc(b, SLANG_METAL_MACOS, 1), STR("MTLB")));
#endif
    T_EQ_INT(bc(b, SLANG_METAL_SIM, 0).len, 0);
    d.bytecode = b;
    str_t h = out_clang(t_arena(), &d);
#if defined(__APPLE__)
    T_ASSERT(pipe_has(h, "static const uint8_t tc_vs_bytecode_metal_macos["));
    T_ASSERT(pipe_has(h, "desc.vertex_func.bytecode.ptr = tc_vs_bytecode_metal_macos;"));
    T_ASSERT(pipe_has(h, "desc.fragment_func.bytecode.ptr = tc_fs_bytecode_metal_macos;"));
#endif
    T_ASSERT(pipe_has(h, "desc.vertex_func.source = (const char*)tc_vs_source_metal_sim;"));
    T_ASSERT(out_bare(t_arena(), &p.diag, &d));
    str_t lib;
#if defined(__APPLE__)
    T_ASSERT(fs_read_file(t_arena(), STR(BC_OUT "_tc_prog_metal_macos_vertex.metallib"), &lib));
    T_EQ_INT(lib.len, bc(b, SLANG_METAL_MACOS, 0).len);
#endif
    T_ASSERT(fs_read_file(t_arena(), STR(BC_OUT "_tc_prog_metal_sim_vertex.metal"), &lib));
}

// a compile error of the Metal compiler becomes an skcc error
TEST(bytecode_metal_error) {
    T_EQ_CSTR(pipe_run(&p, src, slangs, PIPE_BACKEND), "");
    p.sources[SLANG_METAL_MACOS * p.num_snippets + 0] = STR("vertex float4 main0() { return undeclared; }\n");
    out_desc_t d = pipe_out_desc(&p, slangs, BC_OUT);
    str_t* b = ARENA_NEW_N(t_arena(), str_t, SLANG_NUM * p.num_snippets);
    bool ok;
    if (!run_bytecode(b, &d, &ok)) {
        return;
    }
#if defined(__APPLE__)
    T_ASSERT(!ok);
    T_EQ_INT(p.diag.num_errors, 1);
    const diag_msg_t* m = &p.diag.msgs.items[p.diag.msgs.len - 1];
    T_ASSERT(m->kind == DIAG_ERROR);
    T_ASSERT(pipe_has(m->msg, "metal: use of undeclared identifier 'undeclared'"));
#else
    T_ASSERT(ok);
#endif
}

// the Metal tools do not run: one warning per slang, source code
TEST(bytecode_no_tool) {
#if defined(__APPLE__)
    T_EQ_CSTR(pipe_run(&p, src, slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&p, slangs, BC_OUT);
    str_t* b = ARENA_NEW_N(t_arena(), str_t, SLANG_NUM * p.num_snippets);
    const char* path = getenv("PATH");
    str_t saved = str_dup(t_arena(), str_from_cstr(path ? path : ""));
    setenv("PATH", "/nonexistent", 1);
    bool ok = back_bytecode(b, t_arena(), &p.diag, &p.input, d.slangs, p.sources, d.output_path, STR(BC_TMP));
    setenv("PATH", str_cstr(t_arena(), saved), 1);
    T_ASSERT(ok);
    int n = 0;
    for (int i = 0; i < p.diag.msgs.len; i++) {
        n += (p.diag.msgs.items[i].kind == DIAG_WARNING) && pipe_has(p.diag.msgs.items[i].msg, "failed to run Metal tool");
    }
    T_EQ_INT(n, 1);
    T_EQ_INT(bc(b, SLANG_METAL_MACOS, 0).len, 0);
    T_EQ_INT(bc(b, SLANG_METAL_MACOS, 1).len, 0);
#endif
}

void suite_back_bytecode(void) {
    RUN(bytecode_metal);
    RUN(bytecode_metal_error);
    RUN(bytecode_no_tool);
}
