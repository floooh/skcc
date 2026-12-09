// LLM maintained
// tests of the parts the C and Zig writers share (out/common.c),
// see doc/spec/08-output-formats.md.
#include "test.h"
#include "out/common.h"

static out_gen_t common_gen(out_lang_t lang) {
    static _skcc_input_t inp;
    static out_desc_t d;
    d.inp = &inp;
    out_gen_t g;
    out_gen_init(&g, t_arena(), &d, lang);
    return g;
}

TEST(common_case) {
    // as sokol-shdc (pystring capitalize): the rest of each part is lower case
    T_EQ_CSTR(out_pascal_case(t_arena(), _SKCC_STR("vs_params")), "VsParams");
    T_EQ_CSTR(out_pascal_case(t_arena(), _SKCC_STR("myUB")), "Myub");
    T_EQ_CSTR(out_pascal_case(t_arena(), _SKCC_STR("_sign")), "Sign");
    T_EQ_CSTR(out_pascal_case(t_arena(), _SKCC_STR("a__b")), "AB");
    T_EQ_CSTR(out_camel_case(t_arena(), _SKCC_STR("quad_prog")), "quadProg");
    T_EQ_CSTR(out_camel_case(t_arena(), _SKCC_STR("texcube")), "texcube");
}

TEST(common_enum) {
    out_gen_t c = common_gen(OUT_LANG_C);
    out_gen_t z = common_gen(OUT_LANG_ZIG);
    T_EQ_CSTR(_skcc_str_from_cstr(out_enum(&c, "SG_IMAGETYPE_2D")), "SG_IMAGETYPE_2D");
    T_EQ_CSTR(_skcc_str_from_cstr(out_enum(&z, "SG_IMAGETYPE_2D")), "._2D");
    T_EQ_CSTR(_skcc_str_from_cstr(out_enum(&z, "SG_SHADERSTAGE_VERTEX")), ".VERTEX");
    T_EQ_CSTR(_skcc_str_from_cstr(out_enum(&z, "SG_BACKEND_METAL_SIMULATOR")), ".METAL_SIMULATOR");
    T_EQ_CSTR(_skcc_str_from_cstr(out_enum(&z, "SG_IMAGESAMPLETYPE_UNFILTERABLE_FLOAT")), ".UNFILTERABLE_FLOAT");
    T_EQ_CSTR(_skcc_str_from_cstr(out_enum(&z, "INVALID")), "INVALID");
}

TEST(common_cbl) {
    // comment block lines: indented by 4, empty lines and trailing spaces removed
    out_gen_t c = common_gen(OUT_LANG_C);
    out_cbl(&c, "a\n");
    out_cbl(&c, "\n");
    out_cbl(&c, "b  \n");
    T_EQ_CSTR(_skcc_sb_str(&c.sb), "    a\n\n    b\n");
    out_gen_t z = common_gen(OUT_LANG_ZIG);
    out_cbl(&z, "a\n");
    out_cbl(&z, "\n");
    T_EQ_CSTR(_skcc_sb_str(&z.sb), "//    a\n//\n");
}

TEST(common_struct_name) {
    out_gen_t c = common_gen(OUT_LANG_C);
    c.prefix = _SKCC_STR("tc_");
    T_EQ_CSTR(out_struct_name(&c, _SKCC_STR("vs_params")), "tc_vs_params_t");
    out_gen_t z = common_gen(OUT_LANG_ZIG);
    T_EQ_CSTR(out_struct_name(&z, _SKCC_STR("vs_params")), "VsParams");
}

void suite_out_common(void) {
    RUN(common_case);
    RUN(common_enum);
    RUN(common_cbl);
    RUN(common_struct_name);
}
