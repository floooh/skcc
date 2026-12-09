// LLM maintained
// zig: the sokol Zig module writer (-f sokol_zig).
// See doc/spec/08-output-formats.md.
#pragma once
#include "out/out.h"

// the Zig module text
_skcc_str_t out_zig(_skcc_arena_t* a, const out_desc_t* desc);
