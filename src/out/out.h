// LLM maintained
// out: output writers, one .c file each: sokol.c (C header for sokol_gfx.h,
// -f sokol, sokol_impl, sokol_decl), bare.c (one source file per program
// stage and slang, -f bare), yaml.c (reflection file, -f bare_yaml).
// out.c has the shared parts.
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
str_t out_binary(const out_desc_t* desc, slang_t sl, int snippet);
// entry point name: "main0" for MSL, else "main"
const char* out_entry_name(slang_t s);
// instance name of a uniform block in the slang's own module (GL uniform names)
str_t out_ub_inst_name(const out_desc_t* desc, const refl_program_t* p, const refl_ub_t* ub, slang_t sl);
// slot of a texture or sampler by name, -1 when not found
int out_view_slot(const refl_bindings_t* b, str_t tex_name);
int out_sampler_slot(const refl_bindings_t* b, str_t smp_name);

// --- parts shared by the sokol writers (out/common.c) ---

typedef enum {
    OUT_LANG_C,
    OUT_LANG_ZIG,
} out_lang_t;

// line writer of a sokol writer
typedef struct {
    arena_t* a;
    const out_desc_t* d;
    out_lang_t lang;
    strbuf_t sb;
    int indent;
    str_t prefix;               // name prefix: "<module>_" (C), "" (Zig)
    const char* func_prefix;    // C: "static inline " or "" (sokol_impl)
} out_gen_t;

void out_gen_init(out_gen_t* g, arena_t* a, const out_desc_t* desc, out_lang_t lang);
// indented line (the format has the '\n')
void out_l(out_gen_t* g, const char* fmt, ...);
#define OUT_OPEN(g, ...) do { out_l(g, __VA_ARGS__); (g)->indent += 4; } while (0)
#define OUT_CLOSE(g, ...) do { (g)->indent -= 4; out_l(g, __VA_ARGS__); } while (0)
// comment block line ("//" prefix in Zig), trailing white space removed
void out_cbl(out_gen_t* g, const char* fmt, ...);
int out_roundup(int v, int r);
// enum value name from the C name: as is in C, ".VERTEX", "._2D" in Zig
const char* out_enum(const out_gen_t* g, const char* c_name);
// "vs_params" -> "VsParams" / "vsParams" (as sokol-shdc)
str_t out_pascal_case(arena_t* a, str_t name);
str_t out_camel_case(arena_t* a, str_t name);
// "<module>_<name>_t" (C), "<Name>" (Zig)
str_t out_struct_name(const out_gen_t* g, str_t name);
// C names: "SG_SHADERSTAGE_VERTEX", "SG_BACKEND_GLCORE", "SOKOL_GLCORE"
const char* out_stage_name(stage_t s);
const char* out_backend_name(slang_t s);
const char* out_slang_define(slang_t s);
// "SG_UNIFORMTYPE_FLOAT4" for float, vec2-4, int, ivec2-4, mat4, else NULL
const char* out_uniform_type(const refl_type_t* t);
// @ctype mapping of a type, or NULL
const input_ctype_t* out_ctype(const out_gen_t* g, const refl_type_t* t);
// the comment block with the overview
void out_gen_header(out_gen_t* g);
// per stage snippet and slang: the source as comment, then the byte array
void out_gen_shader_arrays(out_gen_t* g);
// the sg_shader_desc fields of one program and slang (not the label)
void out_gen_desc_fields(out_gen_t* g, const refl_program_t* p, slang_t sl);

// the C header text
str_t out_sokol(arena_t* a, const out_desc_t* desc);
// the Zig module text (-f sokol_zig)
str_t out_zig(arena_t* a, const out_desc_t* desc);
// writes "<output>_<module_><prog>_<slang>_<stage>.<ext>" files, false on a write error
bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc);
// path of a bare file (binary: ".fxc", ".metallib" or no extension)
str_t out_bare_path(arena_t* a, const out_desc_t* desc, const refl_program_t* p, slang_t sl, stage_t st);
// the reflection YAML text (as sokol-shdc -f bare_yaml), stages may be NULL
str_t out_yaml(arena_t* a, const out_desc_t* desc);
// bare files and "<output>_<module_>reflection.yaml", false on a write error
bool out_bare_yaml(arena_t* a, diag_t* d, const out_desc_t* desc);
