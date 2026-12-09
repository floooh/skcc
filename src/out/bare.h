// LLM maintained
// bare: the bare file writer (-f bare). See doc/spec/08-output-formats.md.
#pragma once
#include "out/out.h"

// writes "<output>_<module_><prog>_<slang>_<stage>.<ext>" files, false on a write error
bool out_bare(_skcc_arena_t* a, _skcc_diag_t* d, const out_desc_t* desc);
// path of a bare file (binary: ".fxc", ".metallib" or no extension)
_skcc_str_t out_bare_path(_skcc_arena_t* a, const out_desc_t* desc, const _skcc_refl_program_t* p, _skcc_slang_t sl, _skcc_stage_t st);
