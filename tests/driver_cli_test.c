// LLM maintained
#include "test.h"
#include "driver/cli.h"

static bool parse(int argc, const char* const* argv, options_t* o, strbuf_t* err) {
    sb_init(err, t_arena());
    return cli_parse(t_arena(), argc, argv, o, err);
}

TEST(cli_shdc_style) {
    const char* argv[] = { "skcc", "-i", "a.glsl", "-o", "a.h", "-l", "glsl410:hlsl5", "-f", "sokol_zig",
        "--ifdef", "--reflection", "--defines=A:B", "-e", "msvc", "--genver", "3", "--module", "m" };
    options_t o;
    strbuf_t err;
    T_ASSERT(parse(SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_CSTR(o.input, "a.glsl");
    T_EQ_CSTR(o.output, "a.h");
    T_EQ_INT(o.slangs, SLANG_BIT(SLANG_GLSL410) | SLANG_BIT(SLANG_HLSL5));
    T_EQ_INT(o.format, FORMAT_SOKOL_ZIG);
    T_ASSERT(o.ifdef && o.reflection);
    T_EQ_INT(o.defines.len, 2);
    T_EQ_CSTR(o.defines.items[1], "B");
    T_EQ_INT(o.errfmt, DIAG_FMT_MSVC);
    T_EQ_INT(o.genver, 3);
    T_EQ_CSTR(o.module, "m");
    T_ASSERT(str_starts_with(o.cmdline, STR("skcc -i a.glsl")));
}

TEST(cli_shdc_short_options) {
    const char* argv[] = { "skcc", "-i", "a.glsl", "-o", "a.h", "-l", "glsl410", "-m", "mod", "-r", "-t", "tmp", "--ifdef", "-n" };
    options_t o;
    strbuf_t err;
    T_ASSERT(parse(SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_CSTR(o.module, "mod");
    T_EQ_INT(o.genver, 1);  // sokol-shdc default
    T_ASSERT(o.reflection);
    T_ASSERT(!o.ifdef);
}

TEST(cli_inline_values) {
    const char* argv[] = { "skcc", "--input=x.glsl", "-oout.h", "--slang", "wgsl" };
    options_t o;
    strbuf_t err;
    T_ASSERT(parse(SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_CSTR(o.input, "x.glsl");
    T_EQ_CSTR(o.output, "out.h");
    T_EQ_INT(o.slangs, SLANG_BIT(SLANG_WGSL));
}

TEST(cli_stop_after_defaults) {
    const char* argv[] = { "skcc", "-i", "x.glsl", "--x-stop-after", "pp" };
    options_t o;
    strbuf_t err;
    T_ASSERT(parse(SKCC_COUNTOF(argv), argv, &o, &err));
    T_EQ_INT(o.stop_after, STOP_PP);
    T_EQ_INT(o.slangs, SLANG_BIT(SLANG_GLSL410));
    const char* argv2[] = { "skcc", "-i", "x.glsl", "--x-stop-after", "reflect" };
    T_ASSERT(parse(SKCC_COUNTOF(argv2), argv2, &o, &err));
    T_EQ_INT(o.stop_after, STOP_REFLECT);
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
        { 3, { "skcc", "-e", "clang" }, "unknown error format 'clang' (must be gcc or msvc)" },
        { 2, { "skcc", "file" }, "unexpected argument 'file'" },
        { 3, { "skcc", "-l", "hlsl4:hlsl5" }, "only one of hlsl4 or hlsl5 output can be selected" },
        { 3, { "skcc", "-l", "glsl430:glsl410" }, "only one of glsl410 or glsl430 output can be selected" },
    };
    for (int i = 0; i < SKCC_COUNTOF(cases); i++) {
        options_t o;
        strbuf_t err;
        T_ASSERT(!parse(cases[i].argc, cases[i].argv, &o, &err));
        T_EQ_CSTR(sb_str(&err), cases[i].error);
    }
}

TEST(cli_help_text) {
    strbuf_t sb;
    sb_init(&sb, t_arena());
    cli_help(&sb);
    T_ASSERT(sb.len > 100);
    T_ASSERT(str_starts_with(sb_str(&sb), STR("skcc ")));
}

void suite_driver_cli(void) {
    RUN(cli_shdc_style);
    RUN(cli_shdc_short_options);
    RUN(cli_inline_values);
    RUN(cli_stop_after_defaults);
    RUN(cli_errors);
    RUN(cli_help_text);
}
