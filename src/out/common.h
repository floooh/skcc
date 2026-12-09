// LLM maintained
// common: the parts of the sokol writers that C (out/clang.c) and Zig
// (out/zig.c) share. See doc/spec/08-output-formats.md.
#pragma once
#include "out/out.h"

typedef enum {
    OUT_LANG_C,
    OUT_LANG_ZIG,
} out_lang_t;

// line writer of a sokol writer
typedef struct {
    _skcc_arena_t* a;
    const out_desc_t* d;
    out_lang_t lang;
    _skcc_strbuf_t sb;
    int indent;
    _skcc_str_t prefix;               // name prefix: "<module>_" (C), "" (Zig)
    const char* func_prefix;    // C: "static inline " or "" (sokol_impl)
} out_gen_t;

void out_gen_init(out_gen_t* g, _skcc_arena_t* a, const out_desc_t* desc, out_lang_t lang);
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
_skcc_str_t out_pascal_case(_skcc_arena_t* a, _skcc_str_t name);
_skcc_str_t out_camel_case(_skcc_arena_t* a, _skcc_str_t name);
// "<module>_<name>_t" (C), "<Name>" (Zig)
_skcc_str_t out_struct_name(const out_gen_t* g, _skcc_str_t name);
// C names: "SG_SHADERSTAGE_VERTEX", "SG_BACKEND_GLCORE", "SOKOL_GLCORE"
const char* out_stage_name(_skcc_stage_t s);
const char* out_backend_name(_skcc_slang_t s);
const char* out_slang_define(_skcc_slang_t s);
// "SG_UNIFORMTYPE_FLOAT4" for float, vec2-4, int, ivec2-4, mat4, else NULL
const char* out_uniform_type(const _skcc_refl_type_t* t);
// @ctype mapping of a type, or NULL
const _skcc_input_ctype_t* out_ctype(const out_gen_t* g, const _skcc_refl_type_t* t);
// the comment block with the overview
void out_gen_header(out_gen_t* g);
// per stage snippet and slang: the source as comment, then the byte array
void out_gen_shader_arrays(out_gen_t* g);
// the sg_shader_desc fields of one program and slang (not the label)
void out_gen_desc_fields(out_gen_t* g, const _skcc_refl_program_t* p, _skcc_slang_t sl);
