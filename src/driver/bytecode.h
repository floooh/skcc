// LLM maintained
// bytecode: HLSL and Metal bytecode with the platform tools (--bytecode).
// See doc/spec/07-backends.md.
#pragma once

// --bytecode: HLSL (Windows) or Metal (macOS) bytecode of the generated sources,
// made with the platform tools; out and sources are indexed [slang * num_snippets + snippet],
// out len 0: no bytecode; false on a compile error
bool back_bytecode(_skcc_str_t* out, _skcc_arena_t* a, _skcc_diag_t* d, const _skcc_input_t* inp, uint32_t slangs, const _skcc_str_t* sources, _skcc_str_t output_path, _skcc_str_t tmp_dir);
