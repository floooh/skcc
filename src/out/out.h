// LLM maintained
// out: output writers, one .c file each: clang.c (C header for sokol_gfx.h,
// -f sokol, sokol_impl, sokol_decl), zig.c (Zig module, -f sokol_zig),
// bare.c (one source file per program stage and slang, -f bare), yaml.c
// (reflection file, -f bare_yaml). out.c has the shared parts, common.c the
// parts of clang.c and zig.c.
// See doc/spec/08-output-formats.md.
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
    const str_t* bytecode;                  // back_bytecode() result, len 0 or NULL: none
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
    const char* kind;       // "source", or "bytecode" (SPIR-V, --bytecode)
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
// D3D11 compile target ("vs_5_0"), NULL for other slangs
const char* out_hlsl_target(slang_t s, stage_t st);
// binary of a stage snippet: SPIR-V or bytecode, len 0 for source code
// (and for SPIR-V without sources)
str_t out_binary(const out_desc_t* desc, slang_t sl, int snippet);
// entry point name: "main0" for MSL, else "main"
const char* out_entry_name(slang_t s);
// instance name of a uniform block in the slang's own module (GL uniform names)
str_t out_ub_inst_name(const out_desc_t* desc, const refl_program_t* p, const refl_ub_t* ub, slang_t sl);
// slot of a texture or sampler by name, -1 when not found
int out_view_slot(const refl_bindings_t* b, str_t tex_name);
int out_sampler_slot(const refl_bindings_t* b, str_t smp_name);

// the C header text (out/clang.c)
str_t out_clang(arena_t* a, const out_desc_t* desc);
// the Zig module text (-f sokol_zig, out/zig.c)
str_t out_zig(arena_t* a, const out_desc_t* desc);
// writes "<output>_<module_><prog>_<slang>_<stage>.<ext>" files, false on a write error
bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc);
// path of a bare file (binary: ".fxc", ".metallib" or no extension)
str_t out_bare_path(arena_t* a, const out_desc_t* desc, const refl_program_t* p, slang_t sl, stage_t st);
// the reflection YAML text (as sokol-shdc -f bare_yaml), stages may be NULL
str_t out_yaml(arena_t* a, const out_desc_t* desc);
// bare files and "<output>_<module_>reflection.yaml", false on a write error
bool out_bare_yaml(arena_t* a, diag_t* d, const out_desc_t* desc);
