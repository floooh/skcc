// LLM maintained
// back: backend dispatch by shader language. See .claude/spec/07-backends.md.
#pragma once
#include "spirv/reflect.h"
#include "base/target.h"

// source of one stage module (SPIR-V: the binary as bytes); opts: the INPUT_OPT_* bits of
// each option tag (OPTS_GLSL, OPTS_HLSL, OPTS_MSL)
bool back_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, const uint32_t* opts);
