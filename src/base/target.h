// LLM maintained
// target: shader language targets ('slangs') and families.
#pragma once
#include "base/str.h"

typedef enum {
    SLANG_GLSL410,
    SLANG_GLSL430,
    SLANG_GLSL300ES,
    SLANG_GLSL310ES,
    SLANG_HLSL4,
    SLANG_HLSL5,
    SLANG_METAL_MACOS,
    SLANG_METAL_IOS,
    SLANG_METAL_SIM,
    SLANG_WGSL,
    SLANG_SPIRV_VK,
    SLANG_NUM,
} slang_t;

// a family shares one front end run (same preprocessor defines)
typedef enum {
    FAMILY_GLSL,
    FAMILY_HLSL,
    FAMILY_MSL,
    FAMILY_WGSL,
    FAMILY_SPIRV,
    FAMILY_NUM,
} family_t;

#define SLANG_BIT(s) (1u << (s))

const char* slang_name(slang_t s);
// returns SLANG_NUM when the name is unknown
slang_t slang_from_name(str_t name);
family_t slang_family(slang_t s);
// "SOKOL_GLSL" etc., or NULL for FAMILY_SPIRV
const char* family_define(family_t f);
const char* family_name(family_t f);
// parse "glsl410:hlsl5", returns false and the bad name on error
bool slang_parse_list(str_t list, uint32_t* out_mask, str_t* out_bad);
