// LLM maintained
// pipe: in-memory compiler pipeline for the reflect, back and out tests.
// Runs input, front end, lowering, reflection and the GLSL backend.
#pragma once
#include "spirv/reflect.h"
#include "out/out.h"

typedef struct {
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
