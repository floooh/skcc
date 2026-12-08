// LLM maintained
// bare: the bare file writer (-f bare). See doc/spec/08-output-formats.md.
#pragma once
#include "out/out.h"

// writes "<output>_<module_><prog>_<slang>_<stage>.<ext>" files, false on a write error
bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc);
// path of a bare file (binary: ".fxc", ".metallib" or no extension)
str_t out_bare_path(arena_t* a, const out_desc_t* desc, const refl_program_t* p, slang_t sl, stage_t st);
