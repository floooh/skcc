// LLM maintained
// pipe: in-memory compiler pipeline for the reflect, back and out tests.
// Runs input, front end, lowering, reflection and the GLSL backend.
#pragma once
#include "spirv/reflect.h"
#include "out/out.h"

typedef struct {
    bool no_opt;                    // input: skip the optimizer (kept by pipe_run)
    diag_t diag;
    input_t input;
    int num_snippets;
    sema_t* sema;                   // per snippet (GLSL family)
    spv_module_t* mods;
    refl_stage_t* stages;
    bool* stage_ok;
    refl_t refl;
    str_t* sources;                 // [slang * num_snippets + snippet]
    const refl_stage_t** src_stages;
} pipe_t;

typedef enum {
    PIPE_REFLECT,                   // stop after refl_programs
    PIPE_BACKEND,                   // also run glsl_gen for the slangs
} pipe_stop_t;

// returns the first error message, "" on success
str_t pipe_run(pipe_t* p, const char* src, uint32_t slangs, pipe_stop_t stop);
// generated source of a snippet by name, "" when there is none
str_t pipe_source(const pipe_t* p, slang_t slang, const char* snippet);
// program by name, NULL when not found
const refl_program_t* pipe_program(const pipe_t* p, const char* name);
// out_desc_t for out_sokol / out_bare
out_desc_t pipe_out_desc(const pipe_t* p, uint32_t slangs, const char* output);
// number of instructions with an opcode in a module (sections and functions)
int pipe_count_op(const spv_module_t* m, uint16_t op);
// number of functions in a module
int pipe_count_funcs(const spv_module_t* m);
// stage module of a snippet by name, NULL when not found
spv_module_t* pipe_module(pipe_t* p, const char* snippet);
// true when spirv-val accepts a module (or is not built, see tests/build_tools.sh)
bool pipe_spirv_valid(const spv_module_t* m);
// true when glslangValidator accepts all generated GLSL sources (or is not built)
bool pipe_glsl_valid(const pipe_t* p);
