// LLM maintained
#include "test.h"
#include "base/target.h"

TEST(target_names) {
    for (int i = 0; i < SLANG_NUM; i++) {
        T_EQ_INT(slang_from_name(str_from_cstr(slang_name((slang_t)i))), i);
    }
    T_EQ_INT(slang_from_name(STR("glsl100")), SLANG_NUM);
}

TEST(target_families) {
    T_EQ_INT(slang_family(SLANG_GLSL300ES), FAMILY_GLSL);
    T_EQ_INT(slang_family(SLANG_HLSL4), FAMILY_HLSL);
    T_EQ_INT(slang_family(SLANG_METAL_SIM), FAMILY_MSL);
    T_EQ_INT(slang_family(SLANG_WGSL), FAMILY_WGSL);
    T_EQ_INT(slang_family(SLANG_SPIRV_VK), FAMILY_SPIRV);
    T_ASSERT(family_define(FAMILY_SPIRV) == 0);
    T_EQ_CSTR(str_from_cstr(family_define(FAMILY_MSL)), "SOKOL_MSL");
}

TEST(target_parse_list) {
    uint32_t mask = 0;
    str_t bad;
    T_ASSERT(slang_parse_list(STR("glsl410:hlsl5:wgsl"), &mask, &bad));
    T_EQ_INT(mask, SLANG_BIT(SLANG_GLSL410) | SLANG_BIT(SLANG_HLSL5) | SLANG_BIT(SLANG_WGSL));
    T_ASSERT(!slang_parse_list(STR("glsl410:bla"), &mask, &bad));
    T_EQ_CSTR(bad, "bla");
}

void suite_base_target(void) {
    RUN(target_names);
    RUN(target_families);
    RUN(target_parse_list);
}
