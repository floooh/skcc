// LLM maintained
// out: output writers: clang.c/.h (C header for sokol_gfx.h, -f sokol,
// sokol_impl, sokol_decl), zig.c/.h (Zig module, -f sokol_zig), bare.c/.h
// (one source file per program stage and slang, -f bare), yaml.c/.h
// (reflection file, -f bare_yaml). out.c has the shared parts, common.c/.h
// the parts of clang.c and zig.c.
// See doc/spec/08-output-formats.md.
// The command line tool files use the private parts of skcc.h: they are
// compiled in the translation unit of the skcc.h implementation (src/app/main.c).
#pragma once

typedef struct {
    const _skcc_input_t* inp;
    const _skcc_refl_t* refl;                     // programs and merged bindings
    uint32_t slangs;                        // SLANG_BIT() mask
    // per slang and snippet, index [slang * num_snippets + snippet]:
    const _skcc_str_t* sources;                   // generated source, len 0: none
    const _skcc_refl_stage_t* const* stages;      // reflection in the slang's family (names)
    const _skcc_str_t* bytecode;                  // back_bytecode() result, len 0 or NULL: none
    int num_snippets;
    _skcc_str_t output_path;
    _skcc_str_t module;                           // --module, wins over the @module tag
    _skcc_str_t cmdline;
    bool no_log_cmdline;
    int genver;
    bool reflection;
    bool ifdef;
    bool impl;                              // -f sokol_impl
} out_desc_t;

// one shader array of the generated code: a stage snippet in one slang
typedef struct {
    _skcc_slang_t slang;
    _skcc_str_t snippet;          // snippet name
    const char* kind;       // "source", or "bytecode" (SPIR-V, --bytecode)
    _skcc_str_t text;             // readable source for the comment (SPIR-V: a listing)
    _skcc_str_t data;             // array bytes: the source with a trailing 0, or the binary
} out_shader_t;

typedef _SKCC_ARR(out_shader_t) out_shaders_t;

// shader arrays of the selected slangs (slang order, then snippet order)
out_shaders_t out_shaders(_skcc_arena_t* a, const out_desc_t* desc);
// array bytes "0x23," in rows of 16, each row indented by 4 spaces, no
// newline after the last row (same for all languages, as sokol-shdc)
void out_bytes(_skcc_strbuf_t* sb, _skcc_str_t data);
// next line of a text without the '\n' ("" for empty lines), false at the end
bool out_next_line(_skcc_str_t* rest, _skcc_str_t* line);
// name prefix "<module>_" or "" (--module wins over @module)
_skcc_str_t out_prefix(_skcc_arena_t* a, const out_desc_t* desc);
// binary of a stage snippet: SPIR-V or bytecode, len 0 for source code
// (and for SPIR-V without sources)
_skcc_str_t out_binary(const out_desc_t* desc, _skcc_slang_t sl, int snippet);
// instance name of a uniform block in the slang's own module (GL uniform names)
_skcc_str_t out_ub_inst_name(const out_desc_t* desc, const _skcc_refl_program_t* p, const _skcc_refl_ub_t* ub, _skcc_slang_t sl);
