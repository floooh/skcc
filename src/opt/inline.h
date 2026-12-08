// LLM maintained
// inline: inlines all function calls into the entry point.
// See .claude/spec/05-optimizer.md (opt/inline).
#pragma once
#include "spirv/spv.h"

// inlines every OpFunctionCall of the entry point function, also the calls
// in inlined code; the other functions stay (opt/dce removes them)
void inline_run(spv_module_t* m);
