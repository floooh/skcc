// LLM maintained
// pipe: in-memory compiler pipeline for the reflect, back and out tests.
// Runs input, front end, lowering, optimizer, reflection and the backends.
#pragma once
#include "out/out.h"
#include "test.h"
#include <string.h>

typedef struct {
    bool no_opt;                    // input: skip the optimizer (kept by pipe_run)
    _skcc_diag_t diag;
    _skcc_input_t input;
    int num_snippets;
    _skcc_sema_t* sema;                   // per snippet (GLSL family)
    _skcc_spv_module_t* mods;
    _skcc_refl_stage_t* stages;
    bool* stage_ok;
    _skcc_refl_t refl;
    _skcc_str_t* sources;                 // [slang * num_snippets + snippet]
    const _skcc_refl_stage_t** src_stages;
} pipe_t;

typedef enum {
    PIPE_REFLECT,                   // stop after refl_programs
    PIPE_BACKEND,                   // also run back_gen for the slangs
} pipe_stop_t;

// returns the first error message, "" on success
_skcc_str_t pipe_run(pipe_t* p, const char* src, uint32_t slangs, pipe_stop_t stop);
// generated source of a snippet by name, "" when there is none
_skcc_str_t pipe_source(const pipe_t* p, _skcc_slang_t slang, const char* snippet);
// program by name, NULL when not found
const _skcc_refl_program_t* pipe_program(const pipe_t* p, const char* name);
// out_desc_t for out_clang / out_bare
out_desc_t pipe_out_desc(const pipe_t* p, uint32_t slangs, const char* output);
// number of instructions with an opcode in a module (sections and functions)
int pipe_count_op(const _skcc_spv_module_t* m, uint16_t op);
// number of functions in a module
int pipe_count_funcs(const _skcc_spv_module_t* m);
// stage module of a snippet by name, NULL when not found
_skcc_spv_module_t* pipe_module(pipe_t* p, const char* snippet);
// true when spirv-val accepts a module (or is not built, see tests/build_tools.sh)
bool pipe_spirv_valid(const _skcc_spv_module_t* m);
// true when the oracles accept all generated sources (missing oracles are skipped):
// glslangValidator (GLSL, HLSL with -D), xcrun metal (MSL), naga or Deno (WGSL),
// spirv-val --target-env vulkan1.0 (SPIR-V)
bool pipe_src_valid(const pipe_t* p);

// true when a warning contains text
bool pipe_has_warning(const pipe_t* p, const char* text);

// true when s contains text
static inline bool pipe_has(_skcc_str_t s, const char* text) {
    size_t n = strlen(text);
    for (int i = 0; i + (int)n <= s.len; i++) {
        if (memcmp(s.ptr + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

// fails when the generated source of a snippet lacks a text (uses the shared pipe tp)
#define T_SRC_HAS(slang, snippet, text) do { \
    _skcc_str_t s_ = pipe_source(&tp, slang, snippet); \
    test_state.num_checks++; \
    if (!pipe_has(s_, text)) { test_failf(__FILE__, __LINE__, "'%s' not found in:\n%.*s", text, _SKCC_STR_ARG(s_)); return; } \
} while (0)

#define T_SRC_HAS_NOT(slang, snippet, text) do { \
    _skcc_str_t s_ = pipe_source(&tp, slang, snippet); \
    test_state.num_checks++; \
    if (pipe_has(s_, text)) { test_failf(__FILE__, __LINE__, "'%s' found in:\n%.*s", text, _SKCC_STR_ARG(s_)); return; } \
} while (0)
