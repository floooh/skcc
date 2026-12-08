// LLM maintained
// dce: dead code elimination (functions, blocks, instructions, variables,
// globals, names, decorations). See doc/spec/05-optimizer.md (opt/dce).
#pragma once
#include "spirv/spv.h"

// returns true when the module changed
bool dce_run(spv_module_t* m);
