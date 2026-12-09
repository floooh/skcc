// LLM maintained
#include "test.h"

// in-memory files for the reader callback
typedef struct {
    const char* path;
    const char* text;
} mem_file_t;

static const mem_file_t* mem_files;

static _skcc_input_read_t mem_read(void* user, _skcc_arena_t* a, _skcc_str_t path) {
    (void)user;
    for (int i = 0; mem_files[i].path; i++) {
        if (_skcc_str_eq_cstr(path, mem_files[i].path)) {
            return (_skcc_input_read_t){ .ok = true, .text = _skcc_str_dup(a, _skcc_str_from_cstr(mem_files[i].text)) };
        }
    }
    return (_skcc_input_read_t){0};
}


static bool input_parse(_skcc_input_t* inp, const mem_file_t* files) {
    mem_files = files;
    _skcc_diag_init(&diag, t_arena());
    return _skcc_input_parse(inp, t_arena(), &diag, _skcc_str_from_cstr(files[0].path), mem_read, 0);
}

static _skcc_str_t input_first_error(void) {
    return (diag.msgs.len > 0) ? _skcc_diag_format(&diag, &diag.msgs.items[0], t_arena()) : _SKCC_STR("");
}

TEST(input_basic) {
    const mem_file_t files[] = {
        { "dir/shd.glsl",
          "@module bla\n"
          "@ctype mat4 hmm_mat4\n"
          "@header #include \"x.h\"\n"
          "@vs vs\n"
          "@glsl_options flip_vert_y fixup_clipspace\n"
          "in vec4 pos; // comment\n"
          "void main() { gl_Position = pos; }\n"
          "@end\n"
          "@fs fs\n"
          "out vec4 c;\n"
          "void main() { c = vec4(1); }\n"
          "@end\n"
          "@program prog vs fs\n" },
        { 0, 0 },
    };
    _skcc_input_t inp;
    T_ASSERT(input_parse(&inp, files));
    T_EQ_CSTR(inp.module, "bla");
    T_EQ_INT(inp.ctypes.len, 1);
    T_EQ_CSTR(inp.ctypes.items[0].c_type, "hmm_mat4");
    T_EQ_INT(inp.headers.len, 1);
    T_EQ_CSTR(inp.headers.items[0], "#include \"x.h\"");
    T_EQ_INT(inp.snippets.len, 2);
    T_EQ_INT(inp.snippets.items[0].kind, _SKCC_SNIPPET_VS);
    T_EQ_INT(inp.snippets.items[0].lines.len, 2);
    T_EQ_INT(inp.snippets.items[0].opts[_SKCC_OPTS_GLSL], _SKCC_INPUT_OPT_FLIP_VERT_Y | _SKCC_INPUT_OPT_FIXUP_CLIPSPACE);
    T_EQ_INT(inp.snippets.items[0].opts[_SKCC_OPTS_HLSL], 0);
    T_EQ_INT(inp.programs.len, 1);
    T_EQ_INT(inp.programs.items[0].vs, 0);
    T_EQ_INT(inp.programs.items[0].fs, 1);
    T_EQ_INT(inp.programs.items[0].cs, -1);
    // comment removed, origin kept
    const _skcc_input_line_t* l = &inp.lines.items[inp.snippets.items[0].lines.items[0]];
    T_EQ_CSTR(_skcc_str_trim(l->text), "in vec4 pos;");
    T_EQ_INT(l->loc.line, 6);
}

TEST(input_include_and_block) {
    const mem_file_t files[] = {
        { "dir/main.glsl",
          "@include common.glsl\n"
          "@vs vs\n"
          "@include_block util\n"
          "void main() {}\n"
          "@end\n"
          "@fs fs\n"
          "#pragma sokol @include_block util\n"
          "void main() {}\n"
          "@end\n"
          "@program p vs fs\n" },
        { "dir/common.glsl",
          "@block util\n"
          "float f() { return 1.0; }\n"
          "@end\n" },
        { 0, 0 },
    };
    _skcc_input_t inp;
    T_ASSERT(input_parse(&inp, files));
    int vs = _skcc_input_find_snippet(&inp, _SKCC_STR("vs"));
    T_ASSERT(vs >= 0);
    T_EQ_INT(inp.snippets.items[vs].lines.len, 2);
    const _skcc_input_line_t* l = &inp.lines.items[inp.snippets.items[vs].lines.items[0]];
    T_EQ_CSTR(l->text, "float f() { return 1.0; }");
    T_EQ_CSTR(_skcc_diag_file_path(&diag, l->loc.file), "dir/common.glsl");
    T_EQ_INT(l->loc.line, 2);
    int fs = _skcc_input_find_snippet(&inp, _SKCC_STR("fs"));
    T_EQ_INT(inp.snippets.items[fs].lines.len, 2);
}

TEST(input_compute_and_types) {
    const mem_file_t files[] = {
        { "cs.glsl",
          "@const int NUM 0x10\n"
          "@const uint MASK 255\n"
          "@const bool ON true\n"
          "@image_sample_type tex unfilterable_float\n"
          "@sampler_type smp nonfiltering\n"
          "@cs cs\n"
          "void main() {}\n"
          "@end\n"
          "@program p cs\n" },
        { 0, 0 },
    };
    _skcc_input_t inp;
    T_ASSERT(input_parse(&inp, files));
    T_EQ_INT(inp.consts.len, 3);
    T_EQ_INT(inp.consts.items[0].value, 16);
    T_EQ_INT(inp.consts.items[1].type, _SKCC_CONST_TYPE_UINT);
    T_EQ_INT(inp.consts.items[2].value, 1);
    T_EQ_INT(inp.image_sample_types.items[0].type, _SKCC_SAMPLE_TYPE_UNFILTERABLE_FLOAT);
    T_EQ_INT(inp.sampler_types.items[0].type, _SKCC_SAMPLER_TYPE_NONFILTERING);
    T_EQ_INT(inp.programs.items[0].cs, 0);
}

TEST(input_assemble_source) {
    const mem_file_t files[] = {
        { "a.glsl",
          "@const int N 4\n"
          "@vs vs\n"
          "void main() {}\n"
          "@end\n"
          "@fs fs\n"
          "void main() {}\n"
          "@end\n"
          "@program p vs fs\n" },
        { 0, 0 },
    };
    _skcc_input_t inp;
    T_ASSERT(input_parse(&inp, files));
    _skcc_str_t defs[] = { _SKCC_STR("MY_DEF") };
    _skcc_input_source_t src = _skcc_input_assemble(&inp, 0, _SKCC_FAMILY_HLSL, defs, 1, t_arena());
    T_EQ_CSTR(src.text, "#define SOKOL_HLSL (1)\n#define MY_DEF (1)\nconst int N = 4;\nvoid main() {}\n");
    T_EQ_INT(src.line_locs.len, 4);
    T_EQ_INT(src.line_locs.items[0].file, _SKCC_DIAG_FILE_SKCC);
    T_EQ_INT(src.line_locs.items[2].line, 1);
    T_EQ_INT(src.line_locs.items[3].line, 3);
    src = _skcc_input_assemble(&inp, 0, _SKCC_FAMILY_SPIRV, 0, 0, t_arena());
    T_EQ_CSTR(src.text, "const int N = 4;\nvoid main() {}\n");
}

TEST(input_comments_removed) {
    _skcc_str_t s = _skcc_input_strip_comments(t_arena(), _SKCC_STR("a // b\nc /* d\ne */ f"));
    T_EQ_CSTR(s, "a     \nc     \n     f");
}

typedef struct {
    const char* src;
    const char* error;
} input_err_case_t;

TEST(input_errors) {
    static const input_err_case_t cases[] = {
        { "@vs vs\nvoid main() {}\n", "x.glsl:2:0: error: final @end missing." },
        { "@vs\n", "x.glsl:1:0: error: @vs tag must have exactly one arg (@vs name)." },
        { "@vs a\n@fs b\n", "x.glsl:2:0: error: @fs tag cannot be inside other tag block (missing @end?)." },
        { "@end\n", "x.glsl:1:0: error: @end tag must come after a @block, @vs or @fs tag." },
        { "@bla\n", "x.glsl:1:0: error: unknown meta tag: @bla" },
        { "@vs a\n@end\n@vs a\n@end\n", "x.glsl:3:0: error: @block, @vs, @fs and @cs tag names must be unique (@vs a)." },
        { "@vs a\n@end\n@program p a b\n", "x.glsl:3:0: error: @fs 'b' not found for @program 'p'." },
        { "@vs a\n@include_block b\n@end\n", "x.glsl:2:0: error: @block 'b' not found for including." },
        { "@fs a\n@glsl_options flip_vert_y\n@end\n", "x.glsl:2:0: error: @glsl_options must be inside a @vs block" },
        { "@const int X 0x100000000\n", "x.glsl:1:0: error: value of int @const 'X' must be a valid 32-bit integer (got '0x100000000')" },
        { "@const int gl_X 1\n", "x.glsl:1:0: error: @const name 'gl_X' must not start with 'gl_' (reserved in GLSL)" },
        { "@image_sample_type tex bla\n", "x.glsl:1:0: error: second arg of @image_sample_type tag must be one of float|unfilterable_float|sint|uint|depth" },
        { "#pragma sokol vs\n", "x.glsl:1:0: error: '#pragma sokol' should be followed by a @tag, got `vs`." },
        { "@include missing.glsl\n", "x.glsl:1:10: error: Failed to open @include file 'missing.glsl'" },
        { "@vs a\n@end\n", "x.glsl:0:0: error: no @program tag found (at least one is required)." },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        const mem_file_t files[] = { { "x.glsl", cases[i].src }, { 0, 0 } };
        _skcc_input_t inp;
        T_ASSERT(!input_parse(&inp, files));
        T_EQ_CSTR(input_first_error(), cases[i].error);
    }
}

TEST(input_include_cycle) {
    const mem_file_t files[] = {
        { "a.glsl", "@include b.glsl\n" },
        { "b.glsl", "\n@include a.glsl\n" },
        { 0, 0 },
    };
    _skcc_input_t inp;
    T_ASSERT(!input_parse(&inp, files));
    T_EQ_CSTR(input_first_error(), "b.glsl:2:10: error: Detected @include file cycle: 'a.glsl'");
}

TEST(input_include_twice) {
    // as sokol-shdc: a second include of a file is an error, also without a cycle
    const mem_file_t files[] = {
        { "a.glsl", "@include b.glsl\n@include b.glsl\n" },
        { "b.glsl", "// b\n" },
        { 0, 0 },
    };
    _skcc_input_t inp;
    T_ASSERT(!input_parse(&inp, files));
    T_EQ_CSTR(input_first_error(), "a.glsl:2:10: error: Detected @include file cycle: 'b.glsl'");
    // a diamond of includes is no exponential fan-out: the second load fails at once
    const mem_file_t diamond[] = {
        { "r.glsl", "@include f0.glsl\n" },
        { "f0.glsl", "@include f1.glsl\n@include f1.glsl\n" },
        { "f1.glsl", "@include f2.glsl\n@include f2.glsl\n" },
        { "f2.glsl", "// leaf\n" },
        { 0, 0 },
    };
    T_ASSERT(!input_parse(&inp, diamond));
    T_EQ_INT(diag.num_errors, 1);
    T_EQ_CSTR(input_first_error(), "f1.glsl:2:10: error: Detected @include file cycle: 'f2.glsl'");
}

void suite_front_input(void) {
    RUN(input_basic);
    RUN(input_include_and_block);
    RUN(input_compute_and_types);
    RUN(input_assemble_source);
    RUN(input_comments_removed);
    RUN(input_errors);
    RUN(input_include_cycle);
    RUN(input_include_twice);
}
