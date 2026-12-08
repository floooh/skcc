// LLM maintained
// opt: runs the optimizer passes in order (inline, then fold and dce until
// nothing changes). See .claude/spec/05-optimizer.md.
#pragma once
#include "spirv/spv.h"

void opt_run(spv_module_t* m);
