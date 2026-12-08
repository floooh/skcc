// LLM maintained
// spirv_vk: SPIR-V binary for sokol_gfx Vulkan. See .claude/spec/07-backends.md.
#pragma once
#include "spirv/reflect.h"

// binary word stream (as bytes) of one stage module, with the descriptor
// sets and bindings of the reflection data
bool spirv_vk_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl);
