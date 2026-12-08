// LLM maintained
// out: output writers, one .c file each: sokol.c (C header for sokol_gfx.h,
// -f sokol, sokol_impl, sokol_decl), bare.c (one source file per program
// stage and slang, -f bare). out.c has the shared parts.
// See .claude/spec/08-output-formats.md.
#pragma once
#include "spirv/reflect.h"
#include "base/target.h"

typedef struct {
    const input_t* inp;
    const refl_t* refl;                     // programs and merged bindings
    uint32_t slangs;                        // SLANG_BIT() mask
    // per slang and snippet, index [slang * num_snippets + snippet]:
    const str_t* sources;                   // generated source, len 0: none
    const refl_stage_t* const* stages;      // reflection in the slang's family (names)
    int num_snippets;
    str_t output_path;
    str_t module;                           // --module, wins over the @module tag
    str_t cmdline;
    bool no_log_cmdline;
    int genver;
    bool reflection;
    bool ifdef;
    bool impl;                              // -f sokol_impl
} out_desc_t;

// name prefix "<module>_" or "" (--module wins over @module)
str_t out_prefix(arena_t* a, const out_desc_t* desc);
// the header text
str_t out_sokol(arena_t* a, const out_desc_t* desc);
// writes "<output>_<module_><prog>_<slang>_<stage>.<ext>" files, false on a write error
bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc);
