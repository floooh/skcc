// LLM maintained
#include "base/target.h"

static const char* slang_names[SLANG_NUM] = {
    "glsl410", "glsl430", "glsl300es", "glsl310es",
    "hlsl4", "hlsl5",
    "metal_macos", "metal_ios", "metal_sim",
    "wgsl",
    "spirv_vk",
};

const char* slang_name(slang_t s) {
    SKCC_ASSERT((s >= 0) && (s < SLANG_NUM));
    return slang_names[s];
}

slang_t slang_from_name(str_t name) {
    for (int i = 0; i < SLANG_NUM; i++) {
        if (str_eq_cstr(name, slang_names[i])) {
            return (slang_t)i;
        }
    }
    return SLANG_NUM;
}

family_t slang_family(slang_t s) {
    switch (s) {
        case SLANG_GLSL410:
        case SLANG_GLSL430:
        case SLANG_GLSL300ES:
        case SLANG_GLSL310ES:
            return FAMILY_GLSL;
        case SLANG_HLSL4:
        case SLANG_HLSL5:
            return FAMILY_HLSL;
        case SLANG_METAL_MACOS:
        case SLANG_METAL_IOS:
        case SLANG_METAL_SIM:
            return FAMILY_MSL;
        case SLANG_WGSL:
            return FAMILY_WGSL;
        case SLANG_SPIRV_VK:
            return FAMILY_SPIRV;
        default:
            SKCC_UNREACHABLE();
            return FAMILY_NUM;
    }
}

const char* family_define(family_t f) {
    switch (f) {
        case FAMILY_GLSL: return "SOKOL_GLSL";
        case FAMILY_HLSL: return "SOKOL_HLSL";
        case FAMILY_MSL: return "SOKOL_MSL";
        case FAMILY_WGSL: return "SOKOL_WGSL";
        case FAMILY_SPIRV: return 0;
        default: SKCC_UNREACHABLE(); return 0;
    }
}

const char* family_name(family_t f) {
    switch (f) {
        case FAMILY_GLSL: return "glsl";
        case FAMILY_HLSL: return "hlsl";
        case FAMILY_MSL: return "msl";
        case FAMILY_WGSL: return "wgsl";
        case FAMILY_SPIRV: return "spirv";
        default: SKCC_UNREACHABLE(); return 0;
    }
}

bool slang_parse_list(str_t list, uint32_t* out_mask, str_t* out_bad) {
    uint32_t mask = 0;
    int start = 0;
    for (int i = 0; i <= list.len; i++) {
        if ((i == list.len) || (list.ptr[i] == ':')) {
            str_t name = str_sub(list, start, i - start);
            slang_t s = slang_from_name(name);
            if (s == SLANG_NUM) {
                *out_bad = name;
                return false;
            }
            mask |= SLANG_BIT(s);
            start = i + 1;
        }
    }
    *out_mask = mask;
    return true;
}
