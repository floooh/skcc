// LLM maintained
// bare writer tests, see doc/spec/08-output-formats.md.
#include "test.h"
#include "pipe.h"
#include "out/bare.h"
#include "base/fs.h"
#include <string.h>

static pipe_t p;

#define BARE_OUT SKCC_TEST_DIR "/../.fibs/skcc-out-test"

static const char* src =
    "@module tc\n"
    "@vs vs\n"
    "in vec4 pos;\nout vec2 uv;\n"
    "void main() { gl_Position = pos; uv = pos.xy; }\n"
    "@end\n"
    "@fs fs\n"
    "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
    "in vec2 uv;\nout vec4 frag_color;\n"
    "void main() { frag_color = texture(sampler2D(tex, smp), uv); }\n"
    "@end\n"
    "@program texcube vs fs\n";

static bool has(str_t s, const char* text) {
    size_t n = strlen(text);
    for (int i = 0; i + (int)n <= s.len; i++) {
        if (memcmp(s.ptr + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

TEST(bare_files) {
    T_EQ_CSTR(pipe_run(&p, src, SLANG_BIT(SLANG_GLSL300ES), PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&p, SLANG_BIT(SLANG_GLSL300ES), BARE_OUT);
    T_ASSERT(out_bare(t_arena(), &p.diag, &d));
    str_t text;
    T_ASSERT(fs_read_file(t_arena(), STR(BARE_OUT "_tc_texcube_glsl300es_vertex.glsl"), &text));
    T_ASSERT(str_starts_with(text, STR("#version 300 es\n")));
    T_ASSERT(fs_read_file(t_arena(), STR(BARE_OUT "_tc_texcube_glsl300es_fragment.glsl"), &text));
    T_ASSERT(has(text, "uniform highp sampler2D tex_smp;"));
}

TEST(bare_module_override) {
    T_EQ_CSTR(pipe_run(&p, src, SLANG_BIT(SLANG_GLSL410), PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&p, SLANG_BIT(SLANG_GLSL410), BARE_OUT);
    d.module = STR("cli");
    T_ASSERT(out_bare(t_arena(), &p.diag, &d));
    str_t text;
    T_ASSERT(fs_read_file(t_arena(), STR(BARE_OUT "_cli_texcube_glsl410_vertex.glsl"), &text));
    T_ASSERT(str_starts_with(text, STR("#version 410\n")));
}

void suite_out_bare(void) {
    RUN(bare_files);
    RUN(bare_module_override);
}
