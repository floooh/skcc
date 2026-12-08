// LLM maintained
// msl: Metal Shading Language backend (metal_macos, metal_ios, metal_sim).
// See .claude/spec/07-backends.md.
#pragma once
#include "spirv/reflect.h"
#include "base/target.h"

// source of one stage module (one function); opts: INPUT_OPT_* bits of @msl_options
bool msl_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, uint32_t opts);
