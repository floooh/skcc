// LLM maintained
#include "test.h"

TEST(target_names) {
    for (int i = 0; i < _SKCC_SLANG_NUM; i++) {
        T_EQ_INT(_skcc_slang_from_name(_skcc_str_from_cstr(_skcc_slang_name((_skcc_slang_t)i))), i);
    }
    T_EQ_INT(_skcc_slang_from_name(_SKCC_STR("glsl100")), _SKCC_SLANG_NUM);
}

TEST(target_families) {
    T_EQ_INT(_skcc_slang_family(_SKCC_SLANG_GLSL300ES), _SKCC_FAMILY_GLSL);
    T_EQ_INT(_skcc_slang_family(_SKCC_SLANG_HLSL4), _SKCC_FAMILY_HLSL);
    T_EQ_INT(_skcc_slang_family(_SKCC_SLANG_METAL_SIM), _SKCC_FAMILY_MSL);
    T_EQ_INT(_skcc_slang_family(_SKCC_SLANG_WGSL), _SKCC_FAMILY_WGSL);
    T_EQ_INT(_skcc_slang_family(_SKCC_SLANG_SPIRV_VK), _SKCC_FAMILY_SPIRV);
    T_ASSERT(_skcc_family_define(_SKCC_FAMILY_SPIRV) == 0);
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_family_define(_SKCC_FAMILY_MSL)), "SOKOL_MSL");
}

TEST(target_parse_list) {
    _skcc_slang_list_t r = _skcc_slang_parse_list(_SKCC_STR("glsl410:hlsl5:wgsl"));
    T_ASSERT(r.ok);
    T_EQ_INT(r.mask, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410) | _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL5) | _SKCC_SLANG_BIT(_SKCC_SLANG_WGSL));
    r = _skcc_slang_parse_list(_SKCC_STR("glsl410:bla"));
    T_ASSERT(!r.ok);
    T_EQ_INT(r.mask, 0);
    T_EQ_CSTR(r.bad, "bla");
}

void suite_base_target(void) {
    RUN(target_names);
    RUN(target_families);
    RUN(target_parse_list);
}
