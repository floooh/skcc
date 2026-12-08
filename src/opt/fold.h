// LLM maintained
// fold: constant folding, branch folding and simple identities.
// See .claude/spec/05-optimizer.md (opt/fold).
#pragma once
#include "spirv/spv.h"

// returns true when the module changed (dead instructions stay for opt/dce)
bool fold_run(spv_module_t* m);
