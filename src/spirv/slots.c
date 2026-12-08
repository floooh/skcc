// LLM maintained
#include "spirv/slots.h"

// sokol_gfx.h binding model. Change this table (and only this table) when
// sokol_gfx.h changes its bind slots or groups.
static const struct {
    int ub_group;           // WGSL group and SPIR-V set of uniform blocks
    int view_group;         // ... of textures, storage buffers and storage images
    int smp_group;          // ... of samplers
    int smp_binding_base;   // WGSL and SPIR-V sampler binding: base + slot
    int msl_sbuf_base;      // MSL buffer index of the first storage buffer
} model = { 0, 1, 1, REFL_MAX_VIEWS, REFL_MAX_UBS };

void slots_allocate(refl_stage_t* out) {
    refl_bindings_t* b = &out->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        refl_ub_t* ub = &b->ubs.items[i];
        ub->hlsl_b = ub->msl_buffer = ub->wgsl_binding = ub->spirv_binding = ub->slot;
        ub->wgsl_group = ub->spirv_set = model.ub_group;
    }
    // views in slot order: HLSL t/u registers and MSL indices are dense;
    // HLSL u registers of fragment shaders come after the render targets
    int hlsl_t = 0;
    int hlsl_u = (out->stage == STAGE_FS) ? (out->max_fs_output + 1) : 0;
    int msl_buffer = model.msl_sbuf_base;
    int msl_texture = 0;
    int glsl_simg = 0;
    for (int slot = 0; slot < REFL_MAX_VIEWS; slot++) {
        for (int i = 0; i < b->textures.len; i++) {
            refl_texture_t* t = &b->textures.items[i];
            if (t->slot == slot) {
                t->wgsl_binding = t->spirv_binding = slot;
                t->wgsl_group = t->spirv_set = model.view_group;
                t->hlsl_t = hlsl_t++;
                t->msl_texture = msl_texture++;
            }
        }
        for (int i = 0; i < b->sbufs.len; i++) {
            refl_sbuf_t* s = &b->sbufs.items[i];
            if (s->slot == slot) {
                s->wgsl_binding = s->spirv_binding = s->glsl_binding = slot;
                s->wgsl_group = s->spirv_set = model.view_group;
                s->hlsl_t = s->hlsl_u = -1;
                if (s->readonly) {
                    s->hlsl_t = hlsl_t++;
                } else {
                    s->hlsl_u = hlsl_u++;
                }
                s->msl_buffer = msl_buffer++;
            }
        }
        for (int i = 0; i < b->simgs.len; i++) {
            refl_simg_t* s = &b->simgs.items[i];
            if (s->slot == slot) {
                s->wgsl_binding = s->spirv_binding = slot;
                s->wgsl_group = s->spirv_set = model.view_group;
                s->hlsl_u = hlsl_u++;
                s->msl_texture = msl_texture++;
                s->glsl_binding = glsl_simg++;
            }
        }
    }
    for (int i = 0; i < b->samplers.len; i++) {
        refl_sampler_t* s = &b->samplers.items[i];
        s->wgsl_binding = s->spirv_binding = s->slot + model.smp_binding_base;
        s->wgsl_group = s->spirv_set = model.smp_group;
        s->hlsl_s = s->msl_sampler = s->slot;
    }
}
