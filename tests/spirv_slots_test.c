// LLM maintained
// backend bind slot tests (spirv/slots), see .claude/spec/06-reflection.md.
#include "test.h"
#include "spirv/slots.h"
#include <string.h>

static refl_stage_t stage;

static void add_texture(int slot) {
    refl_texture_t t;
    memset(&t, 0, sizeof(t));
    t.slot = slot;
    arr_push(t_arena(), &stage.bindings.textures, t);
}

static void add_sbuf(int slot, bool readonly) {
    refl_sbuf_t s;
    memset(&s, 0, sizeof(s));
    s.slot = slot;
    s.readonly = readonly;
    arr_push(t_arena(), &stage.bindings.sbufs, s);
}

static void add_simg(int slot) {
    refl_simg_t s;
    memset(&s, 0, sizeof(s));
    s.slot = slot;
    arr_push(t_arena(), &stage.bindings.simgs, s);
}

TEST(slots_fragment) {
    memset(&stage, 0, sizeof(stage));
    stage.stage = STAGE_FS;
    stage.max_fs_output = 1;
    refl_ub_t ub;
    memset(&ub, 0, sizeof(ub));
    ub.slot = 3;
    arr_push(t_arena(), &stage.bindings.ubs, ub);
    // views out of slot order in the arrays: counters follow the slot order
    add_simg(5);
    add_texture(2);
    add_sbuf(4, false);
    add_sbuf(1, true);
    refl_sampler_t smp;
    memset(&smp, 0, sizeof(smp));
    smp.slot = 2;
    arr_push(t_arena(), &stage.bindings.samplers, smp);
    slots_allocate(&stage);

    const refl_ub_t* u = &stage.bindings.ubs.items[0];
    T_EQ_INT(u->hlsl_b, 3);
    T_EQ_INT(u->msl_buffer, 3);
    T_EQ_INT(u->wgsl_group, 0);
    T_EQ_INT(u->wgsl_binding, 3);
    T_EQ_INT(u->spirv_set, 0);
    T_EQ_INT(u->spirv_binding, 3);

    const refl_sbuf_t* ro = &stage.bindings.sbufs.items[1];     // slot 1
    const refl_texture_t* t = &stage.bindings.textures.items[0]; // slot 2
    const refl_sbuf_t* rw = &stage.bindings.sbufs.items[0];     // slot 4
    const refl_simg_t* si = &stage.bindings.simgs.items[0];     // slot 5
    // HLSL: t registers dense; u registers after the render targets
    T_EQ_INT(ro->hlsl_t, 0);
    T_EQ_INT(ro->hlsl_u, -1);
    T_EQ_INT(t->hlsl_t, 1);
    T_EQ_INT(rw->hlsl_t, -1);
    T_EQ_INT(rw->hlsl_u, 2);
    T_EQ_INT(si->hlsl_u, 3);
    // MSL: storage buffers after the uniform blocks, textures dense
    T_EQ_INT(ro->msl_buffer, REFL_MAX_UBS);
    T_EQ_INT(rw->msl_buffer, REFL_MAX_UBS + 1);
    T_EQ_INT(t->msl_texture, 0);
    T_EQ_INT(si->msl_texture, 1);
    // WGSL and SPIR-V: views in group/set 1 at their slot
    T_EQ_INT(t->wgsl_group, 1);
    T_EQ_INT(t->wgsl_binding, 2);
    T_EQ_INT(rw->spirv_set, 1);
    T_EQ_INT(rw->spirv_binding, 4);
    T_EQ_INT(si->wgsl_binding, 5);
    // GLSL: storage buffers at their slot, storage images dense
    T_EQ_INT(rw->glsl_binding, 4);
    T_EQ_INT(si->glsl_binding, 0);
    // samplers: group/set 1 after the views
    const refl_sampler_t* s = &stage.bindings.samplers.items[0];
    T_EQ_INT(s->hlsl_s, 2);
    T_EQ_INT(s->msl_sampler, 2);
    T_EQ_INT(s->wgsl_group, 1);
    T_EQ_INT(s->wgsl_binding, REFL_MAX_VIEWS + 2);
    T_EQ_INT(s->spirv_set, 1);
    T_EQ_INT(s->spirv_binding, REFL_MAX_VIEWS + 2);
}

TEST(slots_compute) {
    // u registers start at 0 outside fragment shaders
    memset(&stage, 0, sizeof(stage));
    stage.stage = STAGE_CS;
    stage.max_fs_output = 3;
    add_sbuf(0, false);
    add_simg(1);
    slots_allocate(&stage);
    T_EQ_INT(stage.bindings.sbufs.items[0].hlsl_u, 0);
    T_EQ_INT(stage.bindings.simgs.items[0].hlsl_u, 1);
}

void suite_spirv_slots(void) {
    RUN(slots_fragment);
    RUN(slots_compute);
}
