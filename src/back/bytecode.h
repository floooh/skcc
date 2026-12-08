// LLM maintained
// bytecode: HLSL and Metal bytecode with the platform tools (--bytecode).
// See doc/spec/07-backends.md.
#pragma once
#include "front/input.h"

// --bytecode: HLSL (Windows) or Metal (macOS) bytecode of the generated sources,
// made with the platform tools; out and sources are indexed [slang * num_snippets + snippet],
// out len 0: no bytecode; false on a compile error
bool back_bytecode(str_t* out, arena_t* a, diag_t* d, const input_t* inp, uint32_t slangs, const str_t* sources, str_t output_path, str_t tmp_dir);
