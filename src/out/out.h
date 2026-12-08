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

// one shader array of the generated code: a stage snippet in one slang
typedef struct {
    slang_t slang;
    str_t snippet;          // snippet name
    const char* kind;       // "source", or "bytecode" (SPIR-V)
    str_t text;             // readable source for the comment (SPIR-V: a listing)
    str_t data;             // array bytes: the source with a trailing 0, or the binary
} out_shader_t;

typedef ARR(out_shader_t) out_shaders_t;

// shader arrays of the selected slangs (slang order, then snippet order)
out_shaders_t out_shaders(arena_t* a, const out_desc_t* desc);
// array bytes "0x23," in rows of 16, each row indented by 4 spaces, no
// newline after the last row (same for all languages, as sokol-shdc)
void out_bytes(strbuf_t* sb, str_t data);
// next line of a text without the '\n' ("" for empty lines), false at the end
bool out_next_line(str_t* rest, str_t* line);
// name prefix "<module>_" or "" (--module wins over @module)
str_t out_prefix(arena_t* a, const out_desc_t* desc);
// the header text
str_t out_sokol(arena_t* a, const out_desc_t* desc);
// writes "<output>_<module_><prog>_<slang>_<stage>.<ext>" files, false on a write error
bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc);
