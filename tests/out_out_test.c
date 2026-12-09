// LLM maintained
// shared output writer parts (out/out.c), see doc/spec/08-output-formats.md.
#include "test.h"
#include "pipe.h"


TEST(out_lines) {
    _skcc_str_t rest = _SKCC_STR("a\n\nb\r\nc"), line;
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
    rest = _SKCC_STR("x\n");
    T_ASSERT(out_next_line(&rest, &line));
    T_EQ_CSTR(line, "x");
    T_ASSERT(!out_next_line(&rest, &line));
}

TEST(out_byte_rows) {
    char data[17];
    for (int i = 0; i < 17; i++) {
        data[i] = (char)i;
    }
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    out_bytes(&sb, (_skcc_str_t){ data, 17 });
    T_EQ_CSTR(_skcc_sb_str(&sb),
        "    0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,\n"
        "    0x10,");
}

TEST(out_shader_list) {
    uint32_t slangs = _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410) | _SKCC_SLANG_BIT(_SKCC_SLANG_SPIRV_VK);
    T_EQ_CSTR(pipe_run(&tp,
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n", slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&tp, slangs, "x.h");
    out_shaders_t sh = out_shaders(t_arena(), &d);
    // slang order, then snippet order
    T_EQ_INT(sh.len, 4);
    T_ASSERT((sh.items[0].slang == _SKCC_SLANG_GLSL410) && _skcc_str_eq_cstr(sh.items[0].snippet, "vs"));
    T_ASSERT((sh.items[1].slang == _SKCC_SLANG_GLSL410) && _skcc_str_eq_cstr(sh.items[1].snippet, "fs"));
    T_ASSERT((sh.items[2].slang == _SKCC_SLANG_SPIRV_VK) && _skcc_str_eq_cstr(sh.items[2].snippet, "vs"));
    // text: the source plus a trailing 0
    const out_shader_t* t = &sh.items[0];
    T_EQ_CSTR(_skcc_str_from_cstr(t->kind), "source");
    T_EQ_INT(t->data.len, t->text.len + 1);
    T_EQ_INT(t->data.ptr[t->text.len], 0);
    T_ASSERT(_skcc_str_starts_with(t->text, _SKCC_STR("#version 410\n")));
    // SPIR-V: the binary, a listing as text
    const out_shader_t* b = &sh.items[2];
    _skcc_str_t bin = pipe_source(&tp, _SKCC_SLANG_SPIRV_VK, "vs");
    T_EQ_CSTR(_skcc_str_from_cstr(b->kind), "bytecode");
    T_EQ_INT(b->data.len, bin.len);
    T_ASSERT(b->data.ptr == bin.ptr);
    T_ASSERT(pipe_has(b->text, "OpEntryPoint Vertex "));
}

void suite_out_out(void) {
    RUN(out_lines);
    RUN(out_byte_rows);
    RUN(out_shader_list);
}
