// LLM maintained
#include "spirv/reflect.h"
#include <stdarg.h>
#include <stdio.h>

// --- module lookups ---

typedef struct {
    arena_t* a;
    diag_t* d;
    const spv_module_t* m;
    const sema_t* sema;
    const input_t* inp;
    src_loc_t loc;
    bool ok;
} rc_t;

static void error(rc_t* c, const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    diag_error(c->d, c->loc, "%s", buf);
    c->ok = false;
}

static const spv_inst_t* def(const rc_t* c, uint32_t id) {
    return spv_def(c->m, id);
}

static str_t inst_str(const spv_inst_t* i, int k) {
    return (k < i->num_ops) ? str_from_cstr((const char*)&i->ops[k]) : STR("");
}

static str_t name_of(const spv_module_t* m, uint32_t id) {
    for (const spv_inst_t* i = m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == SPV_OP_NAME) && (i->ops[0] == id)) {
            return inst_str(i, 1);
        }
    }
    return STR("");
}

static str_t member_name(const spv_module_t* m, uint32_t sid, int idx) {
    for (const spv_inst_t* i = m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == SPV_OP_MEMBER_NAME) && (i->ops[0] == sid) && (i->ops[1] == (uint32_t)idx)) {
            return inst_str(i, 2);
        }
    }
    return STR("");
}

static bool deco(const spv_module_t* m, uint32_t id, spv_decoration_t d, uint32_t* val) {
    for (const spv_inst_t* i = m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_DECORATE) && (i->ops[0] == id) && (i->ops[1] == (uint32_t)d)) {
            if (val) {
                *val = (i->num_ops > 2) ? i->ops[2] : 0;
            }
            return true;
        }
    }
    return false;
}

static bool mdeco(const spv_module_t* m, uint32_t sid, int idx, spv_decoration_t d, uint32_t* val) {
    for (const spv_inst_t* i = m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_MEMBER_DECORATE) && (i->ops[0] == sid) && (i->ops[1] == (uint32_t)idx) && (i->ops[2] == (uint32_t)d)) {
            if (val) {
                *val = (i->num_ops > 3) ? i->ops[3] : 0;
            }
            return true;
        }
    }
    return false;
}

static int deco_val(const spv_module_t* m, uint32_t id, spv_decoration_t d, int def_val) {
    uint32_t v = 0;
    return deco(m, id, d, &v) ? (int)v : def_val;
}

static int mdeco_val(const spv_module_t* m, uint32_t sid, int idx, spv_decoration_t d) {
    uint32_t v = 0;
    return mdeco(m, sid, idx, d, &v) ? (int)v : 0;
}

// pointee type of a variable
static const spv_inst_t* var_type(const rc_t* c, const spv_inst_t* var) {
    return def(c, def(c, var->type)->ops[1]);
}

static const spv_inst_t* strip_arrays(const rc_t* c, const spv_inst_t* t) {
    while ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
        t = def(c, t->ops[0]);
    }
    return t;
}

// --- struct layouts (same rules as SPIRV-Cross, used by sokol-shdc) ---

static int struct_size(rc_t* c, uint32_t sid, int runtime_count);

static int member_size(rc_t* c, uint32_t sid, int idx) {
    const spv_inst_t* st = def(c, sid);
    uint32_t tid = st->ops[idx];
    const spv_inst_t* t = def(c, tid);
    if (t->op == SPV_OP_TYPE_ARRAY) {
        return deco_val(c->m, tid, SPV_DECO_ARRAY_STRIDE, 0) * (int)def(c, t->ops[1])->ops[0];
    }
    if (t->op == SPV_OP_TYPE_RUNTIME_ARRAY) {
        return 0;
    }
    if (t->op == SPV_OP_TYPE_STRUCT) {
        return struct_size(c, tid, 0);
    }
    if (t->op == SPV_OP_TYPE_MATRIX) {
        int stride = mdeco_val(c->m, sid, idx, SPV_DECO_MATRIX_STRIDE);
        int rows = (int)def(c, t->ops[0])->ops[1];
        return mdeco(c->m, sid, idx, SPV_DECO_ROW_MAJOR, 0) ? (stride * rows) : (stride * (int)t->ops[1]);
    }
    int n = 1;
    if (t->op == SPV_OP_TYPE_VECTOR) {
        n = (int)t->ops[1];
        t = def(c, t->ops[0]);
    }
    int width = ((t->op == SPV_OP_TYPE_INT) || (t->op == SPV_OP_TYPE_FLOAT)) ? (int)t->ops[0] : 32;
    return n * width / 8;
}

static int struct_size(rc_t* c, uint32_t sid, int runtime_count) {
    const spv_inst_t* st = def(c, sid);
    if (st->num_ops == 0) {
        return 0;
    }
    int last = st->num_ops - 1;
    int size = mdeco_val(c->m, sid, last, SPV_DECO_OFFSET) + member_size(c, sid, last);
    if (def(c, st->ops[last])->op == SPV_OP_TYPE_RUNTIME_ARRAY) {
        size += runtime_count * deco_val(c->m, st->ops[last], SPV_DECO_ARRAY_STRIDE, 0);
    }
    return size;
}

static bool parse_item(rc_t* c, uint32_t sid, int idx, refl_type_t* out) {
    memset(out, 0, sizeof(*out));
    out->name = member_name(c->m, sid, idx);
    uint32_t tid = def(c, sid)->ops[idx];
    const spv_inst_t* t = def(c, tid);
    if ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
        out->is_array = true;
        out->array_count = (t->op == SPV_OP_TYPE_ARRAY) ? (int)def(c, t->ops[1])->ops[0] : 0;
        out->array_stride = deco_val(c->m, tid, SPV_DECO_ARRAY_STRIDE, 0);
        tid = t->ops[0];
        t = def(c, tid);
        if ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
            error(c, "arrays of arrays are not supported (struct item %.*s)", STR_ARG(out->name));
            return false;
        }
    }
    const spv_inst_t* e = t;
    out->cols = 1;
    out->rows = 1;
    if (e->op == SPV_OP_TYPE_MATRIX) {
        out->cols = (int)e->ops[1];
        e = def(c, e->ops[0]);
    }
    if (e->op == SPV_OP_TYPE_VECTOR) {
        out->rows = (int)e->ops[1];
        e = def(c, e->ops[0]);
    }
    bool vec = (out->cols == 1);
    bool scalar = vec && (out->rows == 1);
    switch (e->op) {
        case SPV_OP_TYPE_BOOL:
            out->base = vec ? REFL_BASE_BOOL : REFL_BASE_INVALID;
            break;
        case SPV_OP_TYPE_INT:
            if (e->ops[0] == 32) {
                out->base = !vec ? REFL_BASE_INVALID : (e->ops[1] ? REFL_BASE_INT : REFL_BASE_UINT);
            } else if (e->ops[0] == 64) {
                out->base = !scalar ? REFL_BASE_INVALID : (e->ops[1] ? REFL_BASE_INT64 : REFL_BASE_UINT64);
            }
            break;
        case SPV_OP_TYPE_FLOAT:
            out->base = (e->ops[0] == 32) ? REFL_BASE_FLOAT : REFL_BASE_INVALID;
            break;
        case SPV_OP_TYPE_STRUCT:
            out->base = REFL_BASE_STRUCT;
            out->struct_name = name_of(c->m, tid);
            break;
        default:
            break;
    }
    if (out->base == REFL_BASE_INVALID) {
        error(c, "struct item %.*s has unsupported type", STR_ARG(out->name));
        return false;
    }
    if (out->base == REFL_BASE_STRUCT) {
        out->size = struct_size(c, tid, 1);
    } else {
        out->size = member_size(c, sid, idx);
        if ((out->base == REFL_BASE_INT64) || (out->base == REFL_BASE_UINT64)) {
            out->align = 8;
        } else {
            out->align = 4 * ((out->rows == 3) ? 4 : out->rows);
        }
    }
    if (out->cols > 1) {
        out->matrix_stride = mdeco_val(c->m, sid, idx, SPV_DECO_MATRIX_STRIDE);
    }
    out->offset = mdeco_val(c->m, sid, idx, SPV_DECO_OFFSET);
    if (out->base == REFL_BASE_STRUCT) {
        int n = def(c, tid)->num_ops;
        out->items = ARENA_NEW_N(c->a, refl_type_t, SKCC_MAX(n, 1));
        out->num_items = n;
        for (int i = 0; i < n; i++) {
            if (!parse_item(c, tid, i, &out->items[i])) {
                return false;
            }
            out->align = SKCC_MAX(out->align, out->items[i].align);
        }
    }
    return true;
}

static bool parse_toplevel(rc_t* c, uint32_t sid, refl_type_t* out) {
    memset(out, 0, sizeof(*out));
    out->name = name_of(c->m, sid);
    out->base = REFL_BASE_STRUCT;
    out->struct_name = out->name;
    out->cols = 1;
    out->rows = 1;
    out->size = struct_size(c, sid, 1);
    int n = def(c, sid)->num_ops;
    out->items = ARENA_NEW_N(c->a, refl_type_t, SKCC_MAX(n, 1));
    out->num_items = n;
    for (int i = 0; i < n; i++) {
        if (!parse_item(c, sid, i, &out->items[i])) {
            return false;
        }
        out->align = SKCC_MAX(out->align, out->items[i].align);
    }
    // storage buffers: the item size is the array stride
    if ((n == 1) && (out->items[0].base == REFL_BASE_STRUCT) && (out->items[0].array_stride > out->items[0].size)) {
        out->items[0].size = out->items[0].array_stride;
    }
    return true;
}

static bool type_equal(const refl_type_t* a, const refl_type_t* b) {
    if (!str_eq(a->struct_name, b->struct_name) || (a->base != b->base) || (a->cols != b->cols) || (a->rows != b->rows) ||
        (a->is_array != b->is_array) || (a->offset != b->offset) || (a->size != b->size) || (a->align != b->align) ||
        (a->matrix_stride != b->matrix_stride) || (a->array_count != b->array_count) || (a->array_stride != b->array_stride) ||
        (a->num_items != b->num_items)) {
        return false;
    }
    for (int i = 0; i < a->num_items; i++) {
        if (!str_eq(a->items[i].name, b->items[i].name) || !type_equal(&a->items[i], &b->items[i])) {
            return false;
        }
    }
    return true;
}

// --- stage reflection ---

static refl_image_type_t image_type(const spv_inst_t* img) {
    uint32_t dim = img->ops[1];
    bool arrayed = (img->ops[3] != 0);
    if (arrayed) {
        return (dim == SPV_DIM_2D) ? REFL_IMAGE_ARRAY : REFL_IMAGE_INVALID;
    }
    return (dim == SPV_DIM_2D) ? REFL_IMAGE_2D : (dim == SPV_DIM_CUBE) ? REFL_IMAGE_CUBE : (dim == SPV_DIM_3D) ? REFL_IMAGE_3D : REFL_IMAGE_INVALID;
}

// global variable behind a value or pointer, 0 when it isn't one
static uint32_t root_var(const rc_t* c, uint32_t id) {
    for (int guard = 0; guard < 64; guard++) {
        const spv_inst_t* i = def(c, id);
        if (!i) {
            return 0;
        }
        switch (i->op) {
            case SPV_OP_LOAD:
            case SPV_OP_ACCESS_CHAIN:
            case SPV_OP_IMAGE:
            case SPV_OP_COPY_OBJECT:
                id = i->ops[0];
                break;
            case SPV_OP_VARIABLE:
                return (i->ops[0] != SPV_SC_FUNCTION) ? id : 0;
            default:
                return 0;
        }
    }
    return 0;
}

static bool is_dref(uint16_t op) {
    return (op == SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD) || (op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) ||
           (op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD) || (op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD) ||
           (op == SPV_OP_IMAGE_DREF_GATHER);
}

// the binding of a resource as written in the shader, -1 when missing
static int declared_binding(const rc_t* c, str_t name, bool is_block) {
    for (int i = 0; i < c->sema->globals.len; i++) {
        const sym_t* s = c->sema->globals.items[i];
        const type_t* t = s->type;
        while (t && (t->kind == TYPE_ARRAY)) {
            t = t->elem;
        }
        bool block = t && t->is_block;
        if ((block == is_block) && str_eq(block ? t->name : s->name, name)) {
            if (s->binding < 0) {
                // same message and place as glslang in sokol-shdc
                rc_t* mc = (rc_t*)c;
                src_loc_t loc = s->loc;
                loc.col = 0;
                diag_error(mc->d, loc, "'binding' : %s", block ? "uniform/buffer blocks require layout(binding=X)" : "sampler/texture/image requires layout(binding=X)");
                mc->ok = false;
            }
            return s->binding;
        }
    }
    return -1;
}

typedef struct {
    int binding;
    str_t name;
    int kind;       // 0: uniform block, 1: view, 2: sampler
    bool readonly;  // storage buffers
    bool used;
} slot_entry_t;

static bool add_slot(rc_t* c, slot_entry_t* slots, int max, int binding, str_t name, int kind) {
    if ((binding < 0) && !c->ok) {
        return false;   // missing binding, already reported
    }
    static const char* what[3] = { "Uniform block", "Resource", "Sampler" };
    static const char* whats[3] = { "Uniform blocks", "Resources", "Samplers" };
    if ((binding < 0) || (binding >= max)) {
        error(c, "%s %.*s binding %d out of range (must be 0..%d)", what[kind], STR_ARG(name), binding, max - 1);
        return false;
    }
    if (slots[binding].used) {
        error(c, "%s %.*s and %.*s can't have the same binding %d", whats[kind], STR_ARG(name), STR_ARG(slots[binding].name), binding);
        return false;
    }
    slots[binding].used = true;
    slots[binding].name = name;
    slots[binding].binding = binding;
    slots[binding].kind = kind;
    return true;
}

static sample_type_t tag_sample_type(const input_t* inp, str_t name, sample_type_t def_type) {
    for (int i = 0; i < inp->image_sample_types.len; i++) {
        if (str_eq(inp->image_sample_types.items[i].name, name)) {
            return (sample_type_t)inp->image_sample_types.items[i].type;
        }
    }
    return def_type;
}

static sampler_type_t tag_sampler_type(const input_t* inp, str_t name, sampler_type_t def_type) {
    for (int i = 0; i < inp->sampler_types.len; i++) {
        if (str_eq(inp->sampler_types.items[i].name, name)) {
            return (sampler_type_t)inp->sampler_types.items[i].type;
        }
    }
    return def_type;
}

static void scan_interface(rc_t* c, refl_stage_t* out, uint32_t var) {
    const spv_inst_t* v = def(c, var);
    if (deco(c->m, var, SPV_DECO_BUILT_IN, 0)) {
        return;
    }
    bool in = (v->ops[0] == SPV_SC_INPUT);
    const spv_inst_t* t = var_type(c, v);
    uint32_t tid = def(c, v->type)->ops[1];
    int loc = deco_val(c->m, var, SPV_DECO_LOCATION, -1);
    str_t name = name_of(c->m, var);
    if (t->op == SPV_OP_TYPE_STRUCT) {
        if (loc < 0) {
            loc = mdeco_val(c->m, tid, 0, SPV_DECO_LOCATION);
        }
        if (name.len == 0) {
            name = name_of(c->m, tid);
        }
    }
    if ((loc < 0) || (loc >= REFL_MAX_ATTRS)) {
        return;
    }
    refl_attr_t* a = in ? &out->inputs[loc] : &out->outputs[loc];
    a->slot = loc;
    a->name = name;
    a->type.name = name;
    a->type.cols = 1;
    a->type.rows = 1;
    const spv_inst_t* e = strip_arrays(c, t);
    if (e->op == SPV_OP_TYPE_STRUCT) {
        a->type.base = REFL_BASE_STRUCT;
        return;
    }
    if (e->op == SPV_OP_TYPE_MATRIX) {
        a->type.cols = (int)e->ops[1];
        e = def(c, e->ops[0]);
    }
    if (e->op == SPV_OP_TYPE_VECTOR) {
        a->type.rows = (int)e->ops[1];
        e = def(c, e->ops[0]);
    }
    if (e->op == SPV_OP_TYPE_FLOAT) {
        a->type.base = (e->ops[0] == 32) ? REFL_BASE_FLOAT : REFL_BASE_INVALID;
    } else if (e->op == SPV_OP_TYPE_INT) {
        a->type.base = (e->ops[0] != 32) ? REFL_BASE_INVALID : e->ops[1] ? REFL_BASE_INT : REFL_BASE_UINT;
    } else if (e->op == SPV_OP_TYPE_BOOL) {
        a->type.base = REFL_BASE_BOOL;
    }
    if ((v->ops[0] == SPV_SC_OUTPUT) && (out->stage == STAGE_FS) && (loc > out->max_fs_output)) {
        out->max_fs_output = loc;
    }
}

// checks of validate_resource_restrictions() in sokol-shdc
static bool check_ub(rc_t* c, const spv_inst_t* st, str_t name) {
    for (int i = 0; i < st->num_ops; i++) {
        const spv_inst_t* mt = def(c, st->ops[i]);
        int dims = 0;
        while ((mt->op == SPV_OP_TYPE_ARRAY) || (mt->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
            mt = def(c, mt->ops[0]);
            dims++;
        }
        const spv_inst_t* e = mt;
        int vecsize = 1;
        if (e->op == SPV_OP_TYPE_MATRIX) {
            e = def(c, e->ops[0]);
        }
        if (e->op == SPV_OP_TYPE_VECTOR) {
            vecsize = (int)e->ops[1];
            e = def(c, e->ops[0]);
        }
        bool fl = (e->op == SPV_OP_TYPE_FLOAT) && (e->ops[0] == 32);
        bool in = (e->op == SPV_OP_TYPE_INT) && (e->ops[0] == 32) && (e->ops[1] == 1);
        if (!fl && !in) {
            error(c, "uniform block '%.*s': uniform blocks can only contain float or int base types", STR_ARG(name));
            return false;
        }
        if (dims > 0) {
            if (vecsize != 4) {
                error(c, "uniform block '%.*s': arrays must be of type vec4[], ivec4[] or mat4[]", STR_ARG(name));
                return false;
            }
            if (dims > 1) {
                error(c, "uniform block '%.*s': arrays must be 1-dimensional", STR_ARG(name));
                return false;
            }
        }
    }
    return true;
}

static bool can_flatten(const rc_t* c, const spv_inst_t* st) {
    uint16_t base = 0;
    bool sgn = false;
    for (int i = 0; i < st->num_ops; i++) {
        const spv_inst_t* e = strip_arrays(c, def(c, st->ops[i]));
        if (e->op == SPV_OP_TYPE_MATRIX) {
            e = def(c, e->ops[0]);
        }
        if (e->op == SPV_OP_TYPE_VECTOR) {
            e = def(c, e->ops[0]);
        }
        bool s = (e->op == SPV_OP_TYPE_INT) && (e->ops[1] != 0);
        if (base == 0) {
            if ((e->op != SPV_OP_TYPE_FLOAT) && !((e->op == SPV_OP_TYPE_INT) && s)) {
                return false;
            }
            base = e->op;
            sgn = s;
        } else if ((e->op != base) || (s != sgn)) {
            return false;
        }
    }
    return true;
}

// readonly when all members are NonWritable
static bool block_readonly(const rc_t* c, uint32_t sid, uint32_t var) {
    if (deco(c->m, var, SPV_DECO_NON_WRITABLE, 0)) {
        return true;
    }
    const spv_inst_t* st = def(c, sid);
    for (int i = 0; i < st->num_ops; i++) {
        if (!mdeco(c->m, sid, i, SPV_DECO_NON_WRITABLE, 0)) {
            return false;
        }
    }
    return st->num_ops > 0;
}

static void allocate_backend_slots(refl_stage_t* out, slot_entry_t* views) {
    refl_bindings_t* b = &out->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        refl_ub_t* ub = &b->ubs.items[i];
        ub->hlsl_b = ub->msl_buffer = ub->wgsl_binding = ub->spirv_binding = ub->slot;
    }
    int hlsl_t = 0;
    int hlsl_u = (out->stage == STAGE_FS) ? (out->max_fs_output + 1) : 0;
    int msl_buffer = REFL_MAX_UBS;
    int msl_texture = 0;
    int glsl_simg = 0;
    for (int slot = 0; slot < REFL_MAX_VIEWS; slot++) {
        if (!views[slot].used) {
            continue;
        }
        for (int i = 0; i < b->textures.len; i++) {
            refl_texture_t* t = &b->textures.items[i];
            if (t->slot == slot) {
                t->wgsl_binding = t->spirv_binding = slot;
                t->hlsl_t = hlsl_t++;
                t->msl_texture = msl_texture++;
            }
        }
        for (int i = 0; i < b->sbufs.len; i++) {
            refl_sbuf_t* s = &b->sbufs.items[i];
            if (s->slot == slot) {
                s->wgsl_binding = s->spirv_binding = slot;
                s->hlsl_t = s->hlsl_u = -1;
                if (s->readonly) {
                    s->hlsl_t = hlsl_t++;
                } else {
                    s->hlsl_u = hlsl_u++;
                }
                s->msl_buffer = msl_buffer++;
                s->glsl_binding = slot;
            }
        }
        for (int i = 0; i < b->simgs.len; i++) {
            refl_simg_t* s = &b->simgs.items[i];
            if (s->slot == slot) {
                s->wgsl_binding = s->spirv_binding = slot;
                s->hlsl_u = hlsl_u++;
                s->msl_texture = msl_texture++;
                s->glsl_binding = glsl_simg++;
            }
        }
    }
    for (int i = 0; i < b->samplers.len; i++) {
        refl_sampler_t* s = &b->samplers.items[i];
        s->wgsl_binding = s->spirv_binding = s->slot + REFL_MAX_VIEWS;
        s->hlsl_s = s->msl_sampler = s->slot;
    }
}

bool refl_stage(refl_stage_t* out, arena_t* a, diag_t* d, const spv_module_t* m, const sema_t* sema, const input_t* inp, int snippet) {
    memset(out, 0, sizeof(*out));
    rc_t c = { a, d, m, sema, inp, inp->snippets.items[snippet].loc, true };
    out->stage = sema->stage;
    out->snippet = snippet;
    out->snippet_name = inp->snippets.items[snippet].name;
    for (int i = 0; i < REFL_MAX_ATTRS; i++) {
        out->inputs[i].slot = -1;
        out->outputs[i].slot = -1;
    }
    for (int i = 0; i < 3; i++) {
        out->wg_size[i] = 1;
    }
    // ids used by the functions
    bool* used = ARENA_NEW_N(a, bool, m->bound + 1);
    int* idx = ARENA_NEW_N(a, int, 64);
    int idx_cap = 64;
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                if (i->num_ops > idx_cap) {
                    idx_cap = i->num_ops;
                    idx = ARENA_NEW_N(a, int, idx_cap);
                }
                int n = spv_id_operands(i, idx);
                for (int k = 0; k < n; k++) {
                    uint32_t id = i->ops[idx[k]];
                    if (id < m->bound) {
                        used[id] = true;
                    }
                }
            }
        }
    }
    // execution modes
    for (const spv_inst_t* i = m->sections[SPV_SEC_EXECUTION_MODE].first; i; i = i->next) {
        if ((i->ops[1] == SPV_MODE_LOCAL_SIZE) && (i->num_ops >= 5)) {
            for (int k = 0; k < 3; k++) {
                out->wg_size[k] = (int)i->ops[2 + k];
            }
        }
    }
    if (out->stage == STAGE_CS) {
        int n = out->wg_size[0] * out->wg_size[1] * out->wg_size[2];
        if ((n & 31) != 0) {
            error(&c, "compute shader (local_size_x * local_size_y * local_size_z) must be a multiple of 32");
            return false;
        }
    }
    // stage inputs and outputs
    const spv_inst_t* ep = m->sections[SPV_SEC_ENTRY_POINT].first;
    if (ep) {
        // skip the name string: words until the one with a zero byte
        int k = 2;
        for (; k < ep->num_ops; k++) {
            uint32_t w = ep->ops[k];
            if (((w & 0xFF) == 0) || ((w & 0xFF00) == 0) || ((w & 0xFF0000) == 0) || ((w & 0xFF000000u) == 0)) {
                k++;
                break;
            }
        }
        for (; k < ep->num_ops; k++) {
            scan_interface(&c, out, ep->ops[k]);
        }
    }
    // resources
    slot_entry_t ub_slots[REFL_MAX_UBS];
    slot_entry_t view_slots[REFL_MAX_VIEWS];
    slot_entry_t smp_slots[REFL_MAX_SAMPLERS];
    memset(ub_slots, 0, sizeof(ub_slots));
    memset(view_slots, 0, sizeof(view_slots));
    memset(smp_slots, 0, sizeof(smp_slots));
    refl_bindings_t* b = &out->bindings;
    for (const spv_inst_t* v = m->sections[SPV_SEC_GLOBALS].first; v && c.ok; v = v->next) {
        if ((v->op != SPV_OP_VARIABLE) || !used[v->id]) {
            continue;
        }
        uint32_t sc = v->ops[0];
        if ((sc != SPV_SC_UNIFORM) && (sc != SPV_SC_UNIFORM_CONSTANT)) {
            continue;
        }
        uint32_t tid = def(&c, v->type)->ops[1];
        const spv_inst_t* t = def(&c, tid);
        str_t vname = name_of(m, v->id);
        if (sc == SPV_SC_UNIFORM) {
            bool is_buffer = deco(m, tid, SPV_DECO_BUFFER_BLOCK, 0);
            str_t bname = name_of(m, tid);
            str_t inst = (vname.len > 0) ? vname : str_fmt(a, "_%u", v->id);
            if (t->op != SPV_OP_TYPE_STRUCT) {
                error(&c, "arrays of %s blocks are not supported ('%.*s')", is_buffer ? "buffer" : "uniform", STR_ARG(bname));
                break;
            }
            if (!is_buffer) {
                if (!check_ub(&c, t, bname)) {
                    break;
                }
                refl_ub_t ub;
                memset(&ub, 0, sizeof(ub));
                ub.stage = out->stage;
                ub.slot = declared_binding(&c, bname, true);
                ub.name = bname;
                ub.inst_name = inst;
                ub.flattened = can_flatten(&c, t);
                ub.var = v->id;
                if (!add_slot(&c, ub_slots, REFL_MAX_UBS, ub.slot, bname, 0) || !parse_toplevel(&c, tid, &ub.layout)) {
                    break;
                }
                ub.layout.align = 16;
                arr_push(a, &b->ubs, ub);
            } else {
                bool content_valid = false;
                if (t->num_ops == 1) {
                    const spv_inst_t* it = def(&c, t->ops[0]);
                    content_valid = (it->op == SPV_OP_TYPE_RUNTIME_ARRAY) && (def(&c, it->ops[0])->op == SPV_OP_TYPE_STRUCT);
                }
                if (!content_valid) {
                    error(&c, "storage buffer '%.*s': must contain exactly one flexible array of a struct", STR_ARG(bname));
                    break;
                }
                refl_sbuf_t sb;
                memset(&sb, 0, sizeof(sb));
                sb.stage = out->stage;
                sb.readonly = block_readonly(&c, tid, v->id);
                if ((out->stage == STAGE_VS) && !sb.readonly) {
                    error(&c, "storage buffer '%.*s': only 'readonly' SSBOs are allowed in vertex-shaders", STR_ARG(bname));
                    break;
                }
                sb.slot = declared_binding(&c, bname, true);
                sb.name = bname;
                sb.inst_name = inst;
                sb.var = v->id;
                if (!add_slot(&c, view_slots, REFL_MAX_VIEWS, sb.slot, bname, 1) || !parse_toplevel(&c, tid, &sb.layout)) {
                    break;
                }
                if (sb.layout.size != sb.layout.items[0].size) {
                    error(&c, "SSBO struct size doesn't match nested item struct size (in ssbo '%.*s')", STR_ARG(bname));
                    break;
                }
                if (sb.layout.align != sb.layout.items[0].align) {
                    error(&c, "SSBO struct alignment doesn't match nested item struct alignment (in ssbo '%.*s')", STR_ARG(bname));
                    break;
                }
                view_slots[sb.slot].readonly = sb.readonly;
                arr_push(a, &b->sbufs, sb);
            }
            continue;
        }
        // UniformConstant: textures, samplers, storage images
        if ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
            error(&c, "'%.*s': arrays of textures, samplers or images are not supported", STR_ARG(vname));
            break;
        }
        if (t->op == SPV_OP_TYPE_SAMPLED_IMAGE) {
            error(&c, "combined image sampler '%.*s' detected, please use separate textures and samplers", STR_ARG(vname));
            break;
        }
        if (t->op == SPV_OP_TYPE_SAMPLER) {
            refl_sampler_t s;
            memset(&s, 0, sizeof(s));
            s.stage = out->stage;
            s.slot = declared_binding(&c, vname, false);
            s.name = vname;
            s.type = SAMPLER_TYPE_FILTERING;
            s.var = v->id;
            if (!add_slot(&c, smp_slots, REFL_MAX_SAMPLERS, s.slot, vname, 2)) {
                break;
            }
            arr_push(a, &b->samplers, s);
        } else if ((t->op == SPV_OP_TYPE_IMAGE) && (t->ops[5] == 2)) {
            if (out->stage != STAGE_CS) {
                error(&c, "storage image '%.*s': storage images are only allowed in compute-shaders", STR_ARG(vname));
                break;
            }
            if (deco(m, v->id, SPV_DECO_NON_WRITABLE, 0)) {
                error(&c, "storage image '%.*s': storage images cannot be readonly (use regular textures instead)", STR_ARG(vname));
                break;
            }
            if (!refl_pixel_format_name(t->ops[6])) {
                error(&c, "storage image '%.*s': unsupported access format", STR_ARG(vname));
                break;
            }
            refl_simg_t s;
            memset(&s, 0, sizeof(s));
            s.stage = out->stage;
            s.slot = declared_binding(&c, vname, false);
            s.name = vname;
            s.type = image_type(t);
            s.format = t->ops[6];
            s.writeonly = deco(m, v->id, SPV_DECO_NON_READABLE, 0);
            s.var = v->id;
            if (!add_slot(&c, view_slots, REFL_MAX_VIEWS, s.slot, vname, 1)) {
                break;
            }
            arr_push(a, &b->simgs, s);
        } else if (t->op == SPV_OP_TYPE_IMAGE) {
            refl_texture_t tx;
            memset(&tx, 0, sizeof(tx));
            tx.stage = out->stage;
            tx.slot = declared_binding(&c, vname, false);
            tx.name = vname;
            tx.type = image_type(t);
            if (tx.type == REFL_IMAGE_INVALID) {
                error(&c, "texture '%.*s': unsupported texture type (must be texture2D[MS], texture3D, textureCube or texture2DArray)", STR_ARG(vname));
                break;
            }
            const spv_inst_t* st = def(&c, t->ops[0]);
            tx.sample_type = (st->op == SPV_OP_TYPE_INT) ? (st->ops[1] ? SAMPLE_TYPE_SINT : SAMPLE_TYPE_UINT) : SAMPLE_TYPE_FLOAT;
            tx.multisampled = (t->ops[4] != 0);
            tx.var = v->id;
            if (!add_slot(&c, view_slots, REFL_MAX_VIEWS, tx.slot, vname, 1)) {
                break;
            }
            arr_push(a, &b->textures, tx);
        }
    }
    if (!c.ok) {
        return false;
    }
    // texture-sampler pairs and depth comparison
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        for (const spv_block_t* bl = f->first; bl; bl = bl->next) {
            for (const spv_inst_t* i = bl->insts.first; i; i = i->next) {
                if (i->op != SPV_OP_SAMPLED_IMAGE) {
                    continue;
                }
                uint32_t tv = root_var(&c, i->ops[0]);
                uint32_t sv = root_var(&c, i->ops[1]);
                const refl_texture_t* tx = refl_find_texture(b, tv);
                const refl_sampler_t* sm = refl_find_sampler(b, sv);
                if (!tx || !sm) {
                    continue;
                }
                // used with a depth comparison?
                bool shadow = false;
                for (const spv_block_t* b2 = f->first; b2 && !shadow; b2 = b2->next) {
                    for (const spv_inst_t* u = b2->insts.first; u; u = u->next) {
                        if (is_dref(u->op) && (u->ops[0] == i->id)) {
                            shadow = true;
                            break;
                        }
                    }
                }
                refl_pair_t* p = (refl_pair_t*)refl_find_pair(b, tv, sv);
                if (!p) {
                    refl_pair_t np;
                    memset(&np, 0, sizeof(np));
                    np.stage = out->stage;
                    np.slot = b->pairs.len;
                    np.tex_name = tx->name;
                    np.smp_name = sm->name;
                    np.name = str_fmt(a, "%.*s_%.*s", STR_ARG(tx->name), STR_ARG(sm->name));
                    np.tex_var = tv;
                    np.smp_var = sv;
                    arr_push(a, &b->pairs, np);
                    p = &b->pairs.items[b->pairs.len - 1];
                }
                if (shadow) {
                    p->shadow = true;
                    ((refl_texture_t*)tx)->sample_type = SAMPLE_TYPE_DEPTH;
                    ((refl_sampler_t*)sm)->type = SAMPLER_TYPE_COMPARISON;
                }
            }
        }
    }
    // tag overrides
    for (int i = 0; i < b->textures.len; i++) {
        b->textures.items[i].sample_type = tag_sample_type(inp, b->textures.items[i].name, b->textures.items[i].sample_type);
    }
    for (int i = 0; i < b->samplers.len; i++) {
        b->samplers.items[i].type = tag_sampler_type(inp, b->samplers.items[i].name, b->samplers.items[i].type);
    }
    allocate_backend_slots(out, view_slots);
    return true;
}

// --- programs ---

static bool ub_equal(const refl_ub_t* a, const refl_ub_t* b) {
    return (a->stage == b->stage) && str_eq(a->name, b->name) && (a->flattened == b->flattened) && type_equal(&a->layout, &b->layout);
}

static bool sbuf_equal(const refl_sbuf_t* a, const refl_sbuf_t* b) {
    return (a->stage == b->stage) && (a->slot == b->slot) && str_eq(a->name, b->name) && (a->readonly == b->readonly) &&
           type_equal(&a->layout, &b->layout);
}

static bool simg_equal(const refl_simg_t* a, const refl_simg_t* b) {
    return (a->stage == b->stage) && (a->slot == b->slot) && str_eq(a->name, b->name) && (a->type == b->type) &&
           (a->format == b->format) && (a->writeonly == b->writeonly);
}

static bool tex_equal(const refl_texture_t* a, const refl_texture_t* b) {
    return (a->stage == b->stage) && (a->slot == b->slot) && str_eq(a->name, b->name) && (a->type == b->type) &&
           (a->sample_type == b->sample_type) && (a->multisampled == b->multisampled);
}

static bool smp_equal(const refl_sampler_t* a, const refl_sampler_t* b) {
    return (a->stage == b->stage) && (a->slot == b->slot) && str_eq(a->name, b->name) && (a->type == b->type);
}

static bool pair_equal(const refl_pair_t* a, const refl_pair_t* b) {
    return (a->stage == b->stage) && str_eq(a->name, b->name) && str_eq(a->tex_name, b->tex_name) && str_eq(a->smp_name, b->smp_name);
}

#define MERGE(field, eq, msg)                                                                          \
    for (int i = 0; i < src->field.len; i++) {                                                          \
        bool found = false;                                                                             \
        for (int k = 0; k < dst->field.len; k++) {                                                      \
            if (str_eq(dst->field.items[k].name, src->field.items[i].name)) {                           \
                found = true;                                                                           \
                if (!eq(&dst->field.items[k], &src->field.items[i])) {                                  \
                    error(c, msg " '%.*s'", STR_ARG(src->field.items[i].name));                         \
                    return false;                                                                       \
                }                                                                                       \
            }                                                                                           \
        }                                                                                               \
        if (!found) {                                                                                   \
            arr_push(c->a, &dst->field, src->field.items[i]);                                          \
        }                                                                                               \
    }

static bool merge(rc_t* c, refl_bindings_t* dst, const refl_bindings_t* src, bool pairs) {
    // sokol-shdc texts (the pair text is singular)
    MERGE(ubs, ub_equal, "conflicting uniform block definitions found for")
    MERGE(sbufs, sbuf_equal, "conflicting storage buffer definitions found for")
    MERGE(simgs, simg_equal, "conflicting storage image definitions found for")
    MERGE(textures, tex_equal, "conflicting texture definitions found for")
    MERGE(samplers, smp_equal, "conflicting sampler definitions found for")
    if (pairs) {
        MERGE(pairs, pair_equal, "conflicting texture-sampler definition found for")
    }
    return true;
}

#undef MERGE

static bool validate_program(rc_t* c, const refl_bindings_t* b) {
    str_t slots[REFL_MAX_VIEWS];
    memset(slots, 0, sizeof(slots));
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* ub = &b->ubs.items[i];
        if (slots[ub->slot].len > 0) {
            error(c, "uniform blocks '%.*s' and '%.*s' cannot use the same binding %d", STR_ARG(slots[ub->slot]), STR_ARG(ub->name), ub->slot);
            return false;
        }
        slots[ub->slot] = ub->name;
    }
    memset(slots, 0, sizeof(slots));
    for (int kind = 0; kind < 3; kind++) {
        int n = (kind == 0) ? b->sbufs.len : (kind == 1) ? b->simgs.len : b->textures.len;
        for (int i = 0; i < n; i++) {
            int slot = (kind == 0) ? b->sbufs.items[i].slot : (kind == 1) ? b->simgs.items[i].slot : b->textures.items[i].slot;
            str_t name = (kind == 0) ? b->sbufs.items[i].name : (kind == 1) ? b->simgs.items[i].name : b->textures.items[i].name;
            if (slots[slot].len > 0) {
                error(c, "resources '%.*s' and '%.*s' cannot use the same binding %d", STR_ARG(slots[slot]), STR_ARG(name), slot);
                return false;
            }
            slots[slot] = name;
        }
    }
    memset(slots, 0, sizeof(slots));
    for (int i = 0; i < b->samplers.len; i++) {
        const refl_sampler_t* s = &b->samplers.items[i];
        if (slots[s->slot].len > 0) {
            error(c, "samplers '%.*s' and '%.*s' cannot use the same binding %d", STR_ARG(slots[s->slot]), STR_ARG(s->name), s->slot);
            return false;
        }
        slots[s->slot] = s->name;
    }
    return true;
}

static bool attr_equal(const refl_attr_t* a, const refl_attr_t* b) {
    return (a->slot == b->slot) && str_eq(a->name, b->name);
}

bool refl_programs(refl_t* out, arena_t* a, diag_t* d, const input_t* inp, const refl_stage_t* (*stages)[STAGE_NUM]) {
    memset(out, 0, sizeof(*out));
    rc_t c = { a, d, 0, 0, inp, { DIAG_FILE_SKCC, 0, 0 }, true };
    for (int pi = 0; pi < inp->programs.len; pi++) {
        const input_program_t* ip = &inp->programs.items[pi];
        refl_program_t p;
        memset(&p, 0, sizeof(p));
        p.name = ip->name;
        p.loc = ip->loc;
        c.loc = ip->loc;
        for (int s = 0; s < STAGE_NUM; s++) {
            p.stages[s] = stages[pi][s];
            if (p.stages[s] && !merge(&c, &p.bindings, &p.stages[s]->bindings, true)) {
                return false;
            }
        }
        if (p.bindings.pairs.len > REFL_MAX_PAIRS) {
            error(&c, "program uses %d texture-sampler pairs, maximum is %d", p.bindings.pairs.len, REFL_MAX_PAIRS);
            return false;
        }
        for (int i = 0; i < p.bindings.pairs.len; i++) {
            p.bindings.pairs.items[i].slot = i;
        }
        if (!validate_program(&c, &p.bindings)) {
            return false;
        }
        const refl_stage_t* vs = p.stages[STAGE_VS];
        const refl_stage_t* fs = p.stages[STAGE_FS];
        if (vs && fs) {
            for (int slot = 0; slot < REFL_MAX_ATTRS; slot++) {
                const refl_attr_t* vo = &vs->outputs[slot];
                const refl_attr_t* fi = &fs->inputs[slot];
                if (!attr_equal(vo, fi)) {
                    error(&c, "outputs of vs '%.*s' don't match inputs of fs '%.*s' for attr #%d (vs=%.*s,fs=%.*s)", STR_ARG(vs->snippet_name),
                        STR_ARG(fs->snippet_name), slot, STR_ARG(vo->name), STR_ARG(fi->name));
                    return false;
                }
            }
        }
        arr_push(a, &out->programs, p);
    }
    c.loc = (src_loc_t){ DIAG_FILE_SKCC, 0, 0 };
    if (inp->programs.len > 0) {
        c.loc = inp->programs.items[0].loc;
    }
    for (int i = 0; i < out->programs.len; i++) {
        if (!merge(&c, &out->bindings, &out->programs.items[i].bindings, false)) {
            return false;
        }
    }
    for (int i = 0; i < out->bindings.sbufs.len; i++) {
        const refl_type_t* item = &out->bindings.sbufs.items[i].layout.items[0];
        bool found = false;
        for (int k = 0; k < out->sbuf_structs.len; k++) {
            if (str_eq(out->sbuf_structs.items[k].struct_name, item->struct_name)) {
                found = true;
                if (!type_equal(&out->sbuf_structs.items[k], item)) {
                    error(&c, "conflicting struct definitions found for '%.*s'", STR_ARG(item->struct_name));
                    return false;
                }
            }
        }
        if (!found) {
            arr_push(a, &out->sbuf_structs, *item);
        }
    }
    return c.ok;
}

// --- lookups and names ---

#define FIND_BY_VAR(fn, T, field)                                      \
    const T* fn(const refl_bindings_t* b, uint32_t var) {              \
        for (int i = 0; i < b->field.len; i++) {                       \
            if ((var != 0) && (b->field.items[i].var == var)) {       \
                return &b->field.items[i];                             \
            }                                                          \
        }                                                              \
        return 0;                                                      \
    }

FIND_BY_VAR(refl_find_ub, refl_ub_t, ubs)
FIND_BY_VAR(refl_find_texture, refl_texture_t, textures)
FIND_BY_VAR(refl_find_sampler, refl_sampler_t, samplers)
FIND_BY_VAR(refl_find_sbuf, refl_sbuf_t, sbufs)
FIND_BY_VAR(refl_find_simg, refl_simg_t, simgs)

#undef FIND_BY_VAR

const refl_pair_t* refl_find_pair(const refl_bindings_t* b, uint32_t tex_var, uint32_t smp_var) {
    for (int i = 0; i < b->pairs.len; i++) {
        if ((b->pairs.items[i].tex_var == tex_var) && (b->pairs.items[i].smp_var == smp_var)) {
            return &b->pairs.items[i];
        }
    }
    return 0;
}

const char* refl_type_glsl(const refl_type_t* t) {
    static const char* bools[4] = { "bool", "bvec2", "bvec3", "bvec4" };
    static const char* ints[4] = { "int", "ivec2", "ivec3", "ivec4" };
    static const char* uints[4] = { "uint", "uvec2", "uvec3", "uvec4" };
    static const char* floats[4][4] = {
        { "float", "vec2", "vec3", "vec4" },
        { "mat2x1", "mat2", "mat2x3", "mat2x4" },
        { "mat3x1", "mat3x2", "mat3", "mat3x4" },
        { "mat4x1", "mat4x2", "mat4x3", "mat4" },
    };
    int c = t->cols - 1;
    int r = t->rows - 1;
    if ((c < 0) || (c > 3) || (r < 0) || (r > 3)) {
        return "INVALID";
    }
    switch (t->base) {
        case REFL_BASE_BOOL: return (c == 0) ? bools[r] : "INVALID";
        case REFL_BASE_INT: return (c == 0) ? ints[r] : "INVALID";
        case REFL_BASE_UINT: return (c == 0) ? uints[r] : "INVALID";
        case REFL_BASE_FLOAT: return floats[c][r];
        case REFL_BASE_INT64: return "int64_t";
        case REFL_BASE_UINT64: return "uint64_t";
        default: return "INVALID";
    }
}

const char* refl_image_type_name(refl_image_type_t t) {
    switch (t) {
        case REFL_IMAGE_2D: return "SG_IMAGETYPE_2D";
        case REFL_IMAGE_CUBE: return "SG_IMAGETYPE_CUBE";
        case REFL_IMAGE_3D: return "SG_IMAGETYPE_3D";
        case REFL_IMAGE_ARRAY: return "SG_IMAGETYPE_ARRAY";
        default: return "INVALID";
    }
}

const char* refl_pixel_format_name(uint32_t format) {
    // SPIR-V image format value -> sokol_gfx pixel format (NULL: not supported)
    static const char* names[40] = {
        0, "SG_PIXELFORMAT_RGBA32F", "SG_PIXELFORMAT_RGBA16F", "SG_PIXELFORMAT_R32F", "SG_PIXELFORMAT_RGBA8",
        "SG_PIXELFORMAT_RGBA8SN", "SG_PIXELFORMAT_RG32F", "SG_PIXELFORMAT_RG16F", "SG_PIXELFORMAT_RG11B10F",
        "SG_PIXELFORMAT_R16F", "SG_PIXELFORMAT_RGBA16", "SG_PIXELFORMAT_RGB10A2", "SG_PIXELFORMAT_RG16",
        "SG_PIXELFORMAT_RG8", "SG_PIXELFORMAT_R16", "SG_PIXELFORMAT_R8", "SG_PIXELFORMAT_RGBA16SN",
        "SG_PIXELFORMAT_RG16SN", "SG_PIXELFORMAT_RG8SN", "SG_PIXELFORMAT_R16SN", "SG_PIXELFORMAT_R8SN",
        "SG_PIXELFORMAT_RGBA32SI", "SG_PIXELFORMAT_RGBA16SI", "SG_PIXELFORMAT_RGBA8SI", "SG_PIXELFORMAT_R32SI",
        "SG_PIXELFORMAT_RG32SI", "SG_PIXELFORMAT_RG16SI", "SG_PIXELFORMAT_RG8SI", "SG_PIXELFORMAT_R16SI",
        "SG_PIXELFORMAT_R8SI", "SG_PIXELFORMAT_RGBA32UI", "SG_PIXELFORMAT_RGBA16UI", "SG_PIXELFORMAT_RGBA8UI",
        "SG_PIXELFORMAT_R32UI", 0, "SG_PIXELFORMAT_RG32UI", "SG_PIXELFORMAT_RG16UI", "SG_PIXELFORMAT_RG8UI",
        "SG_PIXELFORMAT_R16UI", "SG_PIXELFORMAT_R8UI",
    };
    return (format < 40) ? names[format] : 0;
}

// --- dump ---

static const char* stage_name(stage_t s) {
    return (s == STAGE_VS) ? "vs" : (s == STAGE_FS) ? "fs" : "cs";
}

static void dump_type(strbuf_t* sb, const refl_type_t* t, int indent) {
    sb_printf(sb, "%*s%.*s: %s", indent, "", STR_ARG(t->name), (t->base == REFL_BASE_STRUCT) ? "struct" : refl_type_glsl(t));
    if (t->struct_name.len > 0) {
        sb_printf(sb, " %.*s", STR_ARG(t->struct_name));
    }
    if (t->is_array) {
        sb_printf(sb, "[%d] stride=%d", t->array_count, t->array_stride);
    }
    sb_printf(sb, " offset=%d size=%d align=%d", t->offset, t->size, t->align);
    if (t->matrix_stride > 0) {
        sb_printf(sb, " matrix_stride=%d", t->matrix_stride);
    }
    sb_putc(sb, '\n');
    for (int i = 0; i < t->num_items; i++) {
        dump_type(sb, &t->items[i], indent + 2);
    }
}

static void dump_bindings(strbuf_t* sb, const refl_bindings_t* b, int indent) {
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* u = &b->ubs.items[i];
        sb_printf(sb, "%*subo %.*s %s slot=%d inst=%.*s%s size=%d hlsl=b%d msl=%d wgsl=%d spirv=%d\n", indent, "", STR_ARG(u->name),
            stage_name(u->stage), u->slot, STR_ARG(u->inst_name), u->flattened ? " flattened" : "", u->layout.size, u->hlsl_b,
            u->msl_buffer, u->wgsl_binding, u->spirv_binding);
        for (int k = 0; k < u->layout.num_items; k++) {
            dump_type(sb, &u->layout.items[k], indent + 2);
        }
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        const refl_sbuf_t* s = &b->sbufs.items[i];
        sb_printf(sb, "%*ssbuf %.*s %s slot=%d inst=%.*s%s hlsl=t%d,u%d msl=%d wgsl=%d spirv=%d glsl=%d\n", indent, "", STR_ARG(s->name),
            stage_name(s->stage), s->slot, STR_ARG(s->inst_name), s->readonly ? " readonly" : "", s->hlsl_t, s->hlsl_u, s->msl_buffer,
            s->wgsl_binding, s->spirv_binding, s->glsl_binding);
        for (int k = 0; k < s->layout.num_items; k++) {
            dump_type(sb, &s->layout.items[k], indent + 2);
        }
    }
    for (int i = 0; i < b->simgs.len; i++) {
        const refl_simg_t* s = &b->simgs.items[i];
        sb_printf(sb, "%*ssimg %.*s %s slot=%d %s %s%s hlsl=u%d msl=%d wgsl=%d spirv=%d glsl=%d\n", indent, "", STR_ARG(s->name),
            stage_name(s->stage), s->slot, refl_image_type_name(s->type), refl_pixel_format_name(s->format),
            s->writeonly ? " writeonly" : "", s->hlsl_u, s->msl_texture, s->wgsl_binding, s->spirv_binding, s->glsl_binding);
    }
    for (int i = 0; i < b->textures.len; i++) {
        const refl_texture_t* t = &b->textures.items[i];
        sb_printf(sb, "%*stex %.*s %s slot=%d %s %s%s hlsl=t%d msl=%d wgsl=%d spirv=%d\n", indent, "", STR_ARG(t->name),
            stage_name(t->stage), t->slot, refl_image_type_name(t->type), sample_type_name(t->sample_type),
            t->multisampled ? " ms" : "", t->hlsl_t, t->msl_texture, t->wgsl_binding, t->spirv_binding);
    }
    for (int i = 0; i < b->samplers.len; i++) {
        const refl_sampler_t* s = &b->samplers.items[i];
        sb_printf(sb, "%*ssmp %.*s %s slot=%d %s hlsl=s%d msl=%d wgsl=%d spirv=%d\n", indent, "", STR_ARG(s->name), stage_name(s->stage),
            s->slot, sampler_type_name(s->type), s->hlsl_s, s->msl_sampler, s->wgsl_binding, s->spirv_binding);
    }
    for (int i = 0; i < b->pairs.len; i++) {
        const refl_pair_t* p = &b->pairs.items[i];
        sb_printf(sb, "%*spair %.*s %s slot=%d tex=%.*s smp=%.*s%s\n", indent, "", STR_ARG(p->name), stage_name(p->stage), p->slot,
            STR_ARG(p->tex_name), STR_ARG(p->smp_name), p->shadow ? " shadow" : "");
    }
}

void refl_dump(const refl_t* r, strbuf_t* sb) {
    for (int i = 0; i < r->programs.len; i++) {
        const refl_program_t* p = &r->programs.items[i];
        sb_printf(sb, "program %.*s\n", STR_ARG(p->name));
        for (int s = 0; s < STAGE_NUM; s++) {
            const refl_stage_t* st = p->stages[s];
            if (!st) {
                continue;
            }
            sb_printf(sb, "  %s %.*s", stage_name(st->stage), STR_ARG(st->snippet_name));
            if (st->stage == STAGE_CS) {
                sb_printf(sb, " wg=%d,%d,%d", st->wg_size[0], st->wg_size[1], st->wg_size[2]);
            }
            sb_putc(sb, '\n');
            for (int k = 0; k < REFL_MAX_ATTRS; k++) {
                if (st->inputs[k].slot >= 0) {
                    sb_printf(sb, "    in %d %.*s %s\n", k, STR_ARG(st->inputs[k].name), refl_type_glsl(&st->inputs[k].type));
                }
            }
            for (int k = 0; k < REFL_MAX_ATTRS; k++) {
                if (st->outputs[k].slot >= 0) {
                    sb_printf(sb, "    out %d %.*s %s\n", k, STR_ARG(st->outputs[k].name), refl_type_glsl(&st->outputs[k].type));
                }
            }
        }
        dump_bindings(sb, &p->bindings, 2);
    }
    sb_puts(sb, "bindings\n");
    dump_bindings(sb, &r->bindings, 2);
    for (int i = 0; i < r->sbuf_structs.len; i++) {
        sb_printf(sb, "sbuf struct %.*s\n", STR_ARG(r->sbuf_structs.items[i].struct_name));
        dump_type(sb, &r->sbuf_structs.items[i], 2);
    }
}
