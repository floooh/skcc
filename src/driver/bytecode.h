// LLM maintained
// bytecode: HLSL and Metal bytecode with the platform tools (--bytecode).
// See doc/spec/07-backends.md.
#pragma once

// the message of a compiler error line, empty for other lines:
// "<file>:<line>:<col>: error: <msg>" and "... fatal error: <msg>" (Metal),
// "<file>(<line>,<col>): error X0000: <msg>" (HLSL); lines without a
// location ("xcrun: error: ...": the tool does not run) are not errors
_skcc_str_t bytecode_error_msg(_skcc_str_t line);

// result of back_bytecode()
typedef struct {
    bool ok;                    // false: compile errors are reported
    _skcc_str_t* bytecode;      // [slang * num_snippets + snippet], len 0: no bytecode
} bytecode_res_t;

// --bytecode: HLSL (Windows) or Metal (macOS) bytecode of the generated sources,
// made with the platform tools; sources are indexed [slang * num_snippets + snippet]
bytecode_res_t back_bytecode(_skcc_arena_t* a, _skcc_diag_t* d, const _skcc_input_t* inp, uint32_t slangs, const _skcc_str_t* sources, _skcc_str_t output_path, _skcc_str_t tmp_dir);
