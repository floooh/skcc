// LLM maintained
#include "back/spirv_vk.h"
#include <string.h>

typedef struct {
    uint32_t var;
    uint32_t set;
    uint32_t binding;
    int found;              // bit 0: DescriptorSet patched, bit 1: Binding patched
} vk_bind_t;

typedef ARR(vk_bind_t) vk_binds_t;

static void add(arena_t* a, vk_binds_t* b, uint32_t var, int set, int binding) {
    vk_bind_t v = { var, (uint32_t)set, (uint32_t)binding, 0 };
    arr_push(a, b, v);
}

static vk_bind_t* find(vk_binds_t* b, uint32_t var) {
    for (int i = 0; i < b->len; i++) {
        if (b->items[i].var == var) {
            return &b->items[i];
        }
    }
    return 0;
}

bool spirv_vk_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl) {
    // set and binding of each resource variable (from spirv/slots)
    const refl_bindings_t* rb = &refl->bindings;
    vk_binds_t binds = { 0 };
    for (int i = 0; i < rb->ubs.len; i++) {
        add(a, &binds, rb->ubs.items[i].var, rb->ubs.items[i].spirv_set, rb->ubs.items[i].spirv_binding);
    }
    for (int i = 0; i < rb->textures.len; i++) {
        add(a, &binds, rb->textures.items[i].var, rb->textures.items[i].spirv_set, rb->textures.items[i].spirv_binding);
    }
    for (int i = 0; i < rb->samplers.len; i++) {
        add(a, &binds, rb->samplers.items[i].var, rb->samplers.items[i].spirv_set, rb->samplers.items[i].spirv_binding);
    }
    for (int i = 0; i < rb->sbufs.len; i++) {
        add(a, &binds, rb->sbufs.items[i].var, rb->sbufs.items[i].spirv_set, rb->sbufs.items[i].spirv_binding);
    }
    for (int i = 0; i < rb->simgs.len; i++) {
        add(a, &binds, rb->simgs.items[i].var, rb->simgs.items[i].spirv_set, rb->simgs.items[i].spirv_binding);
    }

    // write the module, then patch the OpDecorate words in the stream
    // (the module is shared with the other targets and stays unchanged)
    spv_words_t w = { 0 };
    spv_write(m, a, &w);
    for (int i = 5; i < w.len;) {
        uint32_t n = w.items[i] >> 16;
        uint32_t op = w.items[i] & 0xFFFF;
        if ((n == 0) || (i + (int)n > w.len)) {
            diag_error(d, loc, "internal error: bad SPIR-V word stream");
            return false;
        }
        if ((op == SPV_OP_DECORATE) && (n == 4)) {
            uint32_t deco = w.items[i + 2];
            vk_bind_t* b = find(&binds, w.items[i + 1]);
            if (b && (deco == SPV_DECO_DESCRIPTOR_SET)) {
                w.items[i + 3] = b->set;
                b->found |= 1;
            } else if (b && (deco == SPV_DECO_BINDING)) {
                w.items[i + 3] = b->binding;
                b->found |= 2;
            }
        }
        i += (int)n;
    }
    for (int i = 0; i < binds.len; i++) {
        if (binds.items[i].found != 3) {
            diag_error(d, loc, "internal error: resource %%%u has no DescriptorSet or Binding decoration", binds.items[i].var);
            return false;
        }
    }
    size_t size = sizeof(uint32_t) * (size_t)w.len;
    char* bytes = ARENA_NEW_N(a, char, size);
    memcpy(bytes, w.items, size);
    out->ptr = bytes;
    out->len = (int)size;
    return true;
}
