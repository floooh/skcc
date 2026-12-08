// LLM maintained
// lower: typed AST of one stage to a SPIR-V module (structured control
// flow, no OpPhi). See .claude/spec/04-spirv-ir.md.
#pragma once
#include "front/sema.h"
#include "spirv/spv.h"

// lower a checked stage, returns false when there are errors (see the diag)
bool lower_run(sema_t* s, arena_t* a, diag_t* d, spv_module_t* out);
