// LLM maintained
// shared output writer parts (out/out.c), see .claude/spec/08-output-formats.md.
#include "test.h"
#include "pipe.h"

static pipe_t p;

TEST(out_lines) {
    str_t rest = STR("a\n\nb\r\nc"), line;
    T_ASSERT(out_next_line(&rest, &line));
    T_EQ_CSTR(line, "a");
    T_ASSERT(out_next_line(&rest, &line));
    T_EQ_CSTR(line, "");
    T_ASSERT(out_next_line(&rest, &line));
    T_EQ_CSTR(line, "b\r");
    T_ASSERT(out_next_line(&rest, &line));
    T_EQ_CSTR(line, "c");
    T_ASSERT(!out_next_line(&rest, &line));
    // a trailing '\n' gives no empty last line
    rest = STR("x\n");
    T_ASSERT(out_next_line(&rest, &line));
    T_EQ_CSTR(line, "x");
    T_ASSERT(!out_next_line(&rest, &line));
}

TEST(out_shader_list) {
    uint32_t slangs = SLANG_BIT(SLANG_GLSL410) | SLANG_BIT(SLANG_SPIRV_VK);
    T_EQ_CSTR(pipe_run(&p,
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n", slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&p, slangs, "x.h");
    out_shaders_t sh = out_shaders(t_arena(), &d);
    // slang order, then snippet order
    T_EQ_INT(sh.len, 4);
    T_ASSERT((sh.items[0].slang == SLANG_GLSL410) && str_eq_cstr(sh.items[0].snippet, "vs"));
    T_ASSERT((sh.items[1].slang == SLANG_GLSL410) && str_eq_cstr(sh.items[1].snippet, "fs"));
    T_ASSERT((sh.items[2].slang == SLANG_SPIRV_VK) && str_eq_cstr(sh.items[2].snippet, "vs"));
    // text: the source plus a trailing 0
    const out_shader_t* t = &sh.items[0];
    T_EQ_CSTR(str_from_cstr(t->kind), "source");
    T_EQ_INT(t->data.len, t->text.len + 1);
    T_EQ_INT(t->data.ptr[t->text.len], 0);
    T_ASSERT(str_starts_with(t->text, STR("#version 410\n")));
    // SPIR-V: the binary, a listing as text
    const out_shader_t* b = &sh.items[2];
    str_t bin = pipe_source(&p, SLANG_SPIRV_VK, "vs");
    T_EQ_CSTR(str_from_cstr(b->kind), "bytecode");
    T_EQ_INT(b->data.len, bin.len);
    T_ASSERT(b->data.ptr == bin.ptr);
    T_ASSERT(pipe_has(b->text, "OpEntryPoint Vertex "));
}

void suite_out_out(void) {
    RUN(out_lines);
    RUN(out_shader_list);
}
