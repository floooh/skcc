// LLM maintained
// yaml: the reflection YAML writer (-f bare_yaml).
// See doc/spec/08-output-formats.md.
#pragma once
#include "out/out.h"

// the reflection YAML text (as sokol-shdc -f bare_yaml), stages may be NULL
str_t out_yaml(arena_t* a, const out_desc_t* desc);
// bare files and "<output>_<module_>reflection.yaml", false on a write error
bool out_bare_yaml(arena_t* a, diag_t* d, const out_desc_t* desc);
