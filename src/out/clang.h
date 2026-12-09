// LLM maintained
// clang: the sokol C header writer (-f sokol, sokol_impl, sokol_decl).
// See doc/spec/08-output-formats.md.
#pragma once
#include "out/out.h"

// the C header text
_skcc_str_t out_clang(_skcc_arena_t* a, const out_desc_t* desc);
