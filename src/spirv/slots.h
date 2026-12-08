// LLM maintained
// slots: backend bind slots of a stage (HLSL registers, MSL indices, WGSL
// groups and bindings, SPIR-V sets and bindings, GLSL bindings). The only
// place that knows the sokol_gfx.h binding model. See .claude/spec/06-reflection.md.
#pragma once
#include "spirv/reflect.h"

// fills the backend slot fields of all resources from their sokol slots
void slots_allocate(refl_stage_t* out);
