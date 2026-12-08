// LLM maintained
#include "back/back.h"
#include "back/glsl.h"
#include "back/hlsl.h"
#include "back/msl.h"
#include "back/spirv_vk.h"
#include "back/wgsl.h"
#include "front/input.h"

bool back_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, const uint32_t* opts) {
    switch (slang_family(slang)) {
        case FAMILY_GLSL: return glsl_gen(out, a, d, loc, m, refl, slang, opts[OPTS_GLSL]);
        case FAMILY_HLSL: return hlsl_gen(out, a, d, loc, m, refl, slang, opts[OPTS_HLSL]);
        case FAMILY_MSL: return msl_gen(out, a, d, loc, m, refl, slang, opts[OPTS_MSL]);
        case FAMILY_WGSL: return wgsl_gen(out, a, d, loc, m, refl, slang);
        case FAMILY_SPIRV: return spirv_vk_gen(out, a, d, loc, m, refl);
        default:
            diag_error(d, loc, "%s output is not implemented", slang_name(slang));
            return false;
    }
}
