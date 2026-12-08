// LLM maintained
// back: backend dispatch by shader language. See .claude/spec/07-backends.md.
#pragma once
#include "spirv/reflect.h"
#include "base/target.h"

// source of one stage module (SPIR-V: the binary as bytes); opts: the INPUT_OPT_* bits of
// each option tag (OPTS_GLSL, OPTS_HLSL, OPTS_MSL)
bool back_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, const uint32_t* opts);
// --bytecode: HLSL (Windows) or Metal (macOS) bytecode of the generated sources,
// made with the platform tools; out and sources are indexed [slang * num_snippets + snippet],
// out len 0: no bytecode; false on a compile error
bool back_bytecode(str_t* out, arena_t* a, diag_t* d, const input_t* inp, uint32_t slangs, const str_t* sources, str_t output_path, str_t tmp_dir);
