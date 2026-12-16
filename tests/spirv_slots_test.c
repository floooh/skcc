// LLM maintained
// backend bind slot tests (spirv/slots), see doc/spec/06-reflection.md.
#include "test.h"
#include <string.h>

static _skcc_refl_stage_t slots_stage;

static void add_texture(int slot) {
    _skcc_refl_texture_t t;
    memset(&t, 0, sizeof(t));
    t.slot = slot;
    _skcc_arr_push(t_arena(), &slots_stage.bindings.textures, t);
}

static void add_sbuf(int slot, bool readonly) {
    _skcc_refl_sbuf_t s;
    memset(&s, 0, sizeof(s));
    s.slot = slot;
    s.readonly = readonly;
    _skcc_arr_push(t_arena(), &slots_stage.bindings.sbufs, s);
}

static void add_simg(int slot) {
    _skcc_refl_simg_t s;
    memset(&s, 0, sizeof(s));
    s.slot = slot;
    _skcc_arr_push(t_arena(), &slots_stage.bindings.simgs, s);
}

TEST(slots_fragment) {
    memset(&slots_stage, 0, sizeof(slots_stage));
    slots_stage.stage = _SKCC_STAGE_FS;
    slots_stage.max_fs_output = 1;
    _skcc_refl_ub_t ub;
    memset(&ub, 0, sizeof(ub));
    ub.slot = 3;
    _skcc_arr_push(t_arena(), &slots_stage.bindings.ubs, ub);
    // views out of slot order in the arrays: counters follow the slot order
    add_simg(5);
    add_texture(2);
    add_sbuf(4, false);
    add_sbuf(1, true);
    _skcc_refl_sampler_t smp;
    memset(&smp, 0, sizeof(smp));
    smp.slot = 2;
    _skcc_arr_push(t_arena(), &slots_stage.bindings.samplers, smp);
    _skcc_slots_allocate(&slots_stage);

    const _skcc_refl_ub_t* u = &slots_stage.bindings.ubs.items[0];
    T_EQ_INT(u->bind.hlsl_b, 3);
    T_EQ_INT(u->bind.msl_buffer, 3);
    T_EQ_INT(u->bind.wgsl_group, 0);
    T_EQ_INT(u->bind.wgsl_binding, 3);
    T_EQ_INT(u->bind.spirv_set, 0);
    T_EQ_INT(u->bind.spirv_binding, 3);

    const _skcc_refl_sbuf_t* ro = &slots_stage.bindings.sbufs.items[1];     // slot 1
    const _skcc_refl_texture_t* t = &slots_stage.bindings.textures.items[0]; // slot 2
    const _skcc_refl_sbuf_t* rw = &slots_stage.bindings.sbufs.items[0];     // slot 4
    const _skcc_refl_simg_t* si = &slots_stage.bindings.simgs.items[0];     // slot 5
    // HLSL: t registers dense; u registers after the render targets
    T_EQ_INT(ro->bind.hlsl_t, 0);
    T_EQ_INT(ro->bind.hlsl_u, -1);
    T_EQ_INT(t->bind.hlsl_t, 1);
    T_EQ_INT(rw->bind.hlsl_t, -1);
    T_EQ_INT(rw->bind.hlsl_u, 2);
    T_EQ_INT(si->bind.hlsl_u, 3);
    // MSL: storage buffers after the uniform blocks, textures dense
    T_EQ_INT(ro->bind.msl_buffer, SKCC_MAX_UNIFORMBLOCK_BINDSLOTS);
    T_EQ_INT(rw->bind.msl_buffer, SKCC_MAX_UNIFORMBLOCK_BINDSLOTS + 1);
    T_EQ_INT(t->bind.msl_texture, 0);
    T_EQ_INT(si->bind.msl_texture, 1);
    // WGSL and SPIR-V: views in group/set 1 at their slot
    T_EQ_INT(t->bind.wgsl_group, 1);
    T_EQ_INT(t->bind.wgsl_binding, 2);
    T_EQ_INT(rw->bind.spirv_set, 1);
    T_EQ_INT(rw->bind.spirv_binding, 4);
    T_EQ_INT(si->bind.wgsl_binding, 5);
    // GLSL: storage buffers at their slot, storage images dense
    T_EQ_INT(rw->bind.glsl_binding, 4);
    T_EQ_INT(si->bind.glsl_binding, 0);
    // samplers: group/set 1 after the views
    const _skcc_refl_sampler_t* s = &slots_stage.bindings.samplers.items[0];
    T_EQ_INT(s->bind.hlsl_s, 2);
    T_EQ_INT(s->bind.msl_sampler, 2);
    T_EQ_INT(s->bind.wgsl_group, 1);
    T_EQ_INT(s->bind.wgsl_binding, SKCC_MAX_VIEW_BINDSLOTS + 2);
    T_EQ_INT(s->bind.spirv_set, 1);
    T_EQ_INT(s->bind.spirv_binding, SKCC_MAX_VIEW_BINDSLOTS + 2);
}

TEST(slots_compute) {
    // u registers start at 0 outside fragment shaders
    memset(&slots_stage, 0, sizeof(slots_stage));
    slots_stage.stage = _SKCC_STAGE_CS;
    slots_stage.max_fs_output = 3;
    add_sbuf(0, false);
    add_simg(1);
    _skcc_slots_allocate(&slots_stage);
    T_EQ_INT(slots_stage.bindings.sbufs.items[0].bind.hlsl_u, 0);
    T_EQ_INT(slots_stage.bindings.simgs.items[0].bind.hlsl_u, 1);
}

void suite_spirv_slots(void) {
    RUN(slots_fragment);
    RUN(slots_compute);
}
