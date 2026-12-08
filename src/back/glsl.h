// LLM maintained
// glsl: GLSL backend (glsl410, glsl430, glsl300es, glsl310es).
// See .claude/spec/07-backends.md.
#pragma once
#include "spirv/reflect.h"
#include "base/target.h"

// source of one stage module; opts: INPUT_OPT_* bits of @glsl_options
bool glsl_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, uint32_t opts);
