// LLM maintained
#include "test.h"
#include "driver/cli.h"

static bool cli_test_parse(int argc, const char* const* argv, options_t* o, _skcc_strbuf_t* err) {
    _skcc_sb_init(err, t_arena());
    return cli_parse(t_arena(), argc, argv, o, err);
}

TEST(cli_shdc_style) {
    const char* argv[] = { "skcc", "-i", "a.glsl", "-o", "a.h", "-l", "glsl410:hlsl5", "-f", "sokol_zig",
        "--ifdef", "--reflection", "--defines=A:B", "-e", "msvc", "--genver", "3", "--module", "m" };
    options_t o;
    _skcc_strbuf_t err;
    T_ASSERT(cli_test_parse(_SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_CSTR(o.input, "a.glsl");
    T_EQ_CSTR(o.output, "a.h");
    T_EQ_INT(o.slangs, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410) | _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL5));
    T_EQ_INT(o.format, FORMAT_SOKOL_ZIG);
    T_ASSERT(o.ifdef && o.reflection);
    T_EQ_INT(o.defines.len, 2);
    T_EQ_CSTR(o.defines.items[1], "B");
    T_EQ_INT(o.errfmt, _SKCC_DIAG_FMT_MSVC);
    T_EQ_INT(o.genver, 3);
    T_EQ_CSTR(o.module, "m");
    T_ASSERT(_skcc_str_starts_with(o.cmdline, _SKCC_STR("skcc -i a.glsl")));
}

TEST(cli_shdc_short_options) {
    const char* argv[] = { "skcc", "-i", "a.glsl", "-o", "a.h", "-l", "glsl410", "-m", "mod", "-r", "-t", "tmp", "--ifdef", "-n" };
    options_t o;
    _skcc_strbuf_t err;
    T_ASSERT(cli_test_parse(_SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_CSTR(o.module, "mod");
    T_EQ_INT(o.genver, 1);  // sokol-shdc default
    T_ASSERT(o.reflection);
    T_ASSERT(!o.ifdef);
}

TEST(cli_inline_values) {
    const char* argv[] = { "skcc", "--input=x.glsl", "-oout.h", "--slang", "wgsl" };
    options_t o;
    _skcc_strbuf_t err;
    T_ASSERT(cli_test_parse(_SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_CSTR(o.input, "x.glsl");
    T_EQ_CSTR(o.output, "out.h");
    T_EQ_INT(o.slangs, _SKCC_SLANG_BIT(_SKCC_SLANG_WGSL));
}

TEST(cli_stop_after_defaults) {
    const char* argv[] = { "skcc", "-i", "x.glsl", "--x-stop-after", "pp" };
    options_t o;
    _skcc_strbuf_t err;
    T_ASSERT(cli_test_parse(_SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_INT(o.stop_after, _SKCC_STOP_PP);
    T_EQ_INT(o.slangs, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410));
    const char* argv2[] = { "skcc", "-i", "x.glsl", "--x-stop-after", "reflect" };
    T_ASSERT(cli_test_parse(_SKCC_COUNTOF(argv2), argv2, &o, &err));
    T_EQ_INT(o.stop_after, _SKCC_STOP_REFLECT);
}

TEST(cli_errors) {
    static const struct { int argc; const char* argv[6]; const char* error; } cases[] = {
        { 3, { "skcc", "-i", "a" }, "no output file (-o)" },
        { 5, { "skcc", "-i", "a", "-o", "b" }, "no shader language (-l)" },
        { 3, { "skcc", "-l", "glsl999" }, "unknown shader language 'glsl999'" },
        { 2, { "skcc", "--bla" }, "unknown option '--bla'" },
        { 2, { "skcc", "-i" }, "option '-i' needs a value" },
        { 2, { "skcc", "--dump=1" }, "option '--dump=1' takes no value" },
        { 3, { "skcc", "-f", "xml" }, "unknown output format 'xml'" },
        { 3, { "skcc", "-f", "sokol_odin" }, "output format 'sokol_odin' is not implemented" },
        { 2, { "skcc", "-d" }, "option '--dump' is not implemented" },
        { 3, { "skcc", "--dependency-file", "a.d" }, "option '--dependency-file' is not implemented" },
        { 3, { "skcc", "-e", "clang" }, "unknown error format 'clang' (must be gcc or msvc)" },
        { 2, { "skcc", "file" }, "unexpected argument 'file'" },
        { 3, { "skcc", "-l", "hlsl4:hlsl5" }, "only one of hlsl4 or hlsl5 output can be selected" },
        { 3, { "skcc", "-l", "glsl430:glsl410" }, "only one of glsl410 or glsl430 output can be selected" },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        options_t o;
        _skcc_strbuf_t err;
        T_ASSERT(!cli_test_parse(cases[i].argc, cases[i].argv, &o, &err));
        T_EQ_CSTR(_skcc_sb_str(&err), cases[i].error);
    }
}

TEST(cli_help_text) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    cli_help(&sb);
    T_ASSERT(sb.len > 100);
    T_ASSERT(_skcc_str_starts_with(_skcc_sb_str(&sb), _SKCC_STR("skcc: ")));
    // only the implemented output formats
    _skcc_str_t help = _skcc_sb_str(&sb);
    int formats = _skcc_str_rfind_char(help, ':');
    _skcc_str_t list = _skcc_str_sub(help, formats, help.len - formats);
    T_EQ_CSTR(list, ": sokol sokol_impl sokol_decl bare bare_yaml sokol_zig\n");
}

void suite_driver_cli(void) {
    RUN(cli_shdc_style);
    RUN(cli_shdc_short_options);
    RUN(cli_inline_values);
    RUN(cli_stop_after_defaults);
    RUN(cli_errors);
    RUN(cli_help_text);
}
