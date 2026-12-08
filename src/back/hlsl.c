// LLM maintained
#include "back/hlsl.h"
#include "back/textgen.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    tg_t g;
    const refl_stage_t* refl;
    slang_t slang;
    uint32_t opts;
    stage_t stage;
    bool sm5;
    bool has_in, has_out;
    uint32_t pos_var;           // gl_Position output, 0: none
    uint32_t coord_var;         // gl_FragCoord input, 0: none
    str_t mask_in, mask_out;    // gl_SampleMaskIn, gl_SampleMask: local arrays
    const char* reported[16];   // features with an error already
    int num_reported;
} hl_t;

#define CTX(g) ((hl_t*)(g)->user)

// error once per feature when ok is false
static bool need(hl_t* c, const char* feature, bool ok) {
    if (!ok) {
        for (int i = 0; i < c->num_reported; i++) {
            if (strcmp(c->reported[i], feature) == 0) {
                c->g.ok = false;
                return false;
            }
        }
        if (c->num_reported < 16) {
            c->reported[c->num_reported++] = feature;
        }
        tg_error(&c->g, "%s is not supported by %s", feature, slang_name(c->slang));
    }
    return ok;
}

static const spv_inst_t* def(hl_t* c, uint32_t id) {
    return tg_def(&c->g, id);
}

static str_t arg(hl_t* c, uint32_t id) {
    return tg_value(&c->g, id).s;
}

// --- types ---

static const char* scalar_name(hl_t* c, uint32_t type) {
    const spv_inst_t* s = tg_scalar_type(&c->g, type);
    switch (s ? s->op : 0) {
        case SPV_OP_TYPE_BOOL: return "bool";
        case SPV_OP_TYPE_INT:
            need(c, "64-bit integers", s->ops[0] != 64);
            return s->ops[1] ? "int" : "uint";
        case SPV_OP_TYPE_FLOAT:
            need(c, "double", s->ops[0] != 64);
            return "float";
        default: return "INVALID";
    }
}

static str_t base_name(hl_t* c, uint32_t type) {
    const spv_inst_t* t = tg_strip_arrays(&c->g, type);
    switch (t ? t->op : 0) {
        case SPV_OP_TYPE_VOID: return STR("void");
        case SPV_OP_TYPE_BOOL:
        case SPV_OP_TYPE_INT:
        case SPV_OP_TYPE_FLOAT: return str_from_cstr(scalar_name(c, t->id));
        case SPV_OP_TYPE_VECTOR: return str_fmt(c->g.a, "%s%u", scalar_name(c, t->id), t->ops[1]);
        case SPV_OP_TYPE_MATRIX:
            // the HLSL matrix holds the transposed GLSL matrix: floatCxR
            return str_fmt(c->g.a, "%s%ux%d", scalar_name(c, t->id), t->ops[1], tg_vec_size(&c->g, t->ops[0]));
        case SPV_OP_TYPE_STRUCT: return tg_name(&c->g, t->id);
        default:
            tg_error(&c->g, "internal error: type %s in HLSL output", t ? spv_op_name(t->op) : "?");
            return STR("INVALID");
    }
}

static str_t array_suffix(hl_t* c, uint32_t type) {
    str_t s = STR("");
    const spv_inst_t* t = def(c, type);
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        uint32_t n = 1;
        tg_const_u32(&c->g, t->ops[1], &n);
        s = str_fmt(c->g.a, "%.*s[%u]", STR_ARG(s), n);
        t = def(c, t->ops[0]);
    }
    return s;
}

static str_t decl(tg_t* g, uint32_t type, str_t name) {
    hl_t* c = CTX(g);
    return str_fmt(g->a, "%.*s %.*s%.*s", STR_ARG(base_name(c, type)), STR_ARG(name), STR_ARG(array_suffix(c, type)));
}

static bool is_aggregate(hl_t* c, uint32_t type) {
    const spv_inst_t* t = def(c, type);
    return t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_STRUCT));
}

// --- constants ---

static tg_expr_t scalar_const(hl_t* c, const spv_inst_t* t, const uint32_t* v) {
    tg_t* g = &c->g;
    if (t->op == SPV_OP_TYPE_FLOAT) {
        if (!need(c, "double", t->ops[0] != 64)) {
            return tg_mk(STR("0.0"), TG_PREC_PRIMARY);
        }
        float f;
        memcpy(&f, v, 4);
        if (isnan(f) || isinf(f)) {
            return tg_fmt(g, TG_PREC_POSTFIX, "asfloat(0x%08xu)", v[0]);
        }
        str_t s = tg_float_literal(g, f);
        return tg_mk(s, (s.ptr[0] == '-') ? TG_PREC_UNARY : TG_PREC_PRIMARY);
    }
    if (t->op == SPV_OP_TYPE_INT) {
        if (!need(c, "64-bit integers", t->ops[0] != 64)) {
            return tg_mk(STR("0"), TG_PREC_PRIMARY);
        }
        if (t->ops[1]) {
            int32_t i = (int32_t)v[0];
            if (i == INT32_MIN) {
                return tg_mk(STR("(-2147483647 - 1)"), TG_PREC_PRIMARY);
            }
            return tg_fmt(g, (i < 0) ? TG_PREC_UNARY : TG_PREC_PRIMARY, "%d", i);
        }
        return tg_fmt(g, TG_PREC_PRIMARY, "%uu", v[0]);
    }
    return tg_mk(v[0] ? STR("true") : STR("false"), TG_PREC_PRIMARY);
}

// brace initializer of a constant (arrays and structs), else its value
static str_t init_list(hl_t* c, uint32_t id) {
    tg_t* g = &c->g;
    const spv_inst_t* i = def(c, id);
    if (!is_aggregate(c, i->type)) {
        return tg_value(g, id).s;
    }
    const spv_inst_t* t = def(c, i->type);
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_puts(&sb, "{ ");
    if (i->op == SPV_OP_CONSTANT_COMPOSITE) {
        for (int k = 0; k < i->num_ops; k++) {
            sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(init_list(c, i->ops[k])));
        }
    } else {
        // null or undef: zero
        uint32_t n = (uint32_t)t->num_ops;
        if (t->op == SPV_OP_TYPE_ARRAY) {
            tg_const_u32(g, t->ops[1], &n);
        }
        for (uint32_t k = 0; k < n; k++) {
            uint32_t et = (t->op == SPV_OP_TYPE_ARRAY) ? t->ops[0] : t->ops[k];
            sb_printf(&sb, "%s%s", k ? ", " : "", is_aggregate(c, et) ? "{ 0 }" : "0");
        }
    }
    sb_puts(&sb, " }");
    return sb_str(&sb);
}

static tg_expr_t constant(tg_t* g, const spv_inst_t* i) {
    hl_t* c = CTX(g);
    const spv_inst_t* t = def(c, i->type);
    if (is_aggregate(c, i->type)) {
        return tg_mk(tg_name(g, i->id), TG_PREC_PRIMARY);     // static const global
    }
    switch (i->op) {
        case SPV_OP_CONSTANT_TRUE:
        case SPV_OP_SPEC_CONSTANT_TRUE:
            return tg_mk(STR("true"), TG_PREC_PRIMARY);
        case SPV_OP_CONSTANT_FALSE:
        case SPV_OP_SPEC_CONSTANT_FALSE:
            return tg_mk(STR("false"), TG_PREC_PRIMARY);
        case SPV_OP_CONSTANT:
        case SPV_OP_SPEC_CONSTANT:
            return scalar_const(c, t, i->ops);
        case SPV_OP_CONSTANT_COMPOSITE:
        case SPV_OP_SPEC_CONSTANT_COMPOSITE:
            return tg_call(g, base_name(c, i->type).ptr, i->ops, i->num_ops);
        default:
            if ((t->op == SPV_OP_TYPE_VECTOR) || (t->op == SPV_OP_TYPE_MATRIX)) {
                return tg_fmt(g, TG_PREC_UNARY, "(%.*s)0", STR_ARG(base_name(c, i->type)));
            }
            {
                static const uint32_t zero[2] = { 0, 0 };
                return scalar_const(c, t, zero);
            }
    }
}

// --- storage buffers: byte offsets, Load and Store ---

typedef struct {
    int off;        // constant part
    str_t dyn;      // dynamic part, "" when none
} boff_t;

static str_t off_str(hl_t* c, const boff_t* o, int add) {
    if (o->dyn.len == 0) {
        return str_fmt(c->g.a, "%d", o->off + add);
    }
    return str_fmt(c->g.a, "%.*s + %d", STR_ARG(o->dyn), o->off + add);
}

typedef ARR(uint32_t) u32_arr_t;

static void chain_indices(hl_t* c, uint32_t ptr, u32_arr_t* out) {
    const spv_inst_t* i = def(c, ptr);
    if (i->op == SPV_OP_ACCESS_CHAIN) {
        chain_indices(c, i->ops[0], out);
        for (int k = 1; k < i->num_ops; k++) {
            arr_push(c->g.a, out, i->ops[k]);
        }
    }
}

// byte offset of a pointer into a storage buffer; returns the pointee type,
// mstride: matrix stride of the last struct member on the way
static uint32_t buf_offset(hl_t* c, uint32_t ptr, uint32_t var, boff_t* o, uint32_t* mstride) {
    tg_t* g = &c->g;
    u32_arr_t idx = { 0 };
    chain_indices(c, ptr, &idx);
    uint32_t type = tg_pointee(g, def(c, var)->type)->id;
    o->off = 0;
    o->dyn = STR("");
    *mstride = 16;
    for (int k = 0; k < idx.len; k++) {
        const spv_inst_t* t = def(c, type);
        uint32_t v = 0, stride = 4;
        bool is_const = tg_const_u32(g, idx.items[k], &v);
        if (t->op == SPV_OP_TYPE_STRUCT) {
            uint32_t off = 0;
            tg_member_deco(g, type, (int)v, SPV_DECO_OFFSET, &off);
            tg_member_deco(g, type, (int)v, SPV_DECO_MATRIX_STRIDE, mstride);
            if (tg_member_deco(g, type, (int)v, SPV_DECO_ROW_MAJOR, 0)) {
                need(c, "row_major matrices in storage buffers", false);
            }
            o->off += (int)off;
            type = t->ops[v];
            continue;
        }
        if ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
            tg_deco(g, type, SPV_DECO_ARRAY_STRIDE, &stride);
        } else if (t->op == SPV_OP_TYPE_MATRIX) {
            stride = *mstride;
        }
        if (is_const) {
            o->off += (int)(v * stride);
        } else {
            str_t term = str_fmt(g->a, "%.*s * %u", STR_ARG(tg_operand(g, idx.items[k], TG_PREC_MUL)), stride);
            o->dyn = (o->dyn.len == 0) ? term : str_fmt(g->a, "%.*s + %.*s", STR_ARG(o->dyn), STR_ARG(term));
        }
        type = t->ops[0];
    }
    return type;
}

// value of a scalar, vector or matrix at a byte offset
static str_t buf_load(hl_t* c, str_t buf, const boff_t* o, int add, uint32_t type, uint32_t mstride) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, type);
    if (t->op == SPV_OP_TYPE_MATRIX) {
        strbuf_t sb;
        sb_init(&sb, g->a);
        sb_printf(&sb, "%.*s(", STR_ARG(base_name(c, type)));
        for (uint32_t k = 0; k < t->ops[1]; k++) {
            sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(buf_load(c, buf, o, add + (int)(k * mstride), t->ops[0], mstride)));
        }
        sb_putc(&sb, ')');
        return sb_str(&sb);
    }
    int n = tg_vec_size(g, type);
    str_t raw = str_fmt(g->a, "%.*s.Load%s(%.*s)", STR_ARG(buf), (n > 1) ? str_fmt(g->a, "%d", n).ptr : "", STR_ARG(off_str(c, o, add)));
    const char* s = scalar_name(c, type);
    if (s[0] == 'f') {
        return str_fmt(g->a, "asfloat(%.*s)", STR_ARG(raw));
    }
    if (s[0] == 'i') {
        return str_fmt(g->a, "asint(%.*s)", STR_ARG(raw));
    }
    if (s[0] == 'b') {
        return str_fmt(g->a, "(%.*s != 0u)", STR_ARG(raw));
    }
    return raw;
}

// writes "dst = <value>;" lines for any type
static void buf_load_into(hl_t* c, str_t dst, str_t buf, const boff_t* o, int add, uint32_t type, uint32_t mstride) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, type);
    if (t->op == SPV_OP_TYPE_STRUCT) {
        for (int k = 0; k < t->num_ops; k++) {
            uint32_t off = 0, ms = 16;
            tg_member_deco(g, type, k, SPV_DECO_OFFSET, &off);
            tg_member_deco(g, type, k, SPV_DECO_MATRIX_STRIDE, &ms);
            str_t d = str_fmt(g->a, "%.*s.%.*s", STR_ARG(dst), STR_ARG(tg_member_name(g, type, k)));
            buf_load_into(c, d, buf, o, add + (int)off, t->ops[k], ms);
        }
    } else if (t->op == SPV_OP_TYPE_ARRAY) {
        uint32_t n = 0, stride = 4;
        tg_const_u32(g, t->ops[1], &n);
        tg_deco(g, type, SPV_DECO_ARRAY_STRIDE, &stride);
        for (uint32_t k = 0; k < n; k++) {
            buf_load_into(c, str_fmt(g->a, "%.*s[%u]", STR_ARG(dst), k), buf, o, add + (int)(k * stride), t->ops[0], mstride);
        }
    } else {
        tg_line(g, "%.*s = %.*s;", STR_ARG(dst), STR_ARG(buf_load(c, buf, o, add, type, mstride)));
    }
}

static void buf_store(hl_t* c, str_t buf, const boff_t* o, int add, uint32_t type, uint32_t mstride, str_t val) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, type);
    switch (t->op) {
        case SPV_OP_TYPE_STRUCT:
            for (int k = 0; k < t->num_ops; k++) {
                uint32_t off = 0, ms = 16;
                tg_member_deco(g, type, k, SPV_DECO_OFFSET, &off);
                tg_member_deco(g, type, k, SPV_DECO_MATRIX_STRIDE, &ms);
                str_t v = str_fmt(g->a, "%.*s.%.*s", STR_ARG(val), STR_ARG(tg_member_name(g, type, k)));
                buf_store(c, buf, o, add + (int)off, t->ops[k], ms, v);
            }
            return;
        case SPV_OP_TYPE_ARRAY:
        case SPV_OP_TYPE_MATRIX: {
            uint32_t n = t->ops[1], stride = mstride;
            if (t->op == SPV_OP_TYPE_ARRAY) {
                tg_const_u32(g, t->ops[1], &n);
                tg_deco(g, type, SPV_DECO_ARRAY_STRIDE, &stride);
            }
            for (uint32_t k = 0; k < n; k++) {
                buf_store(c, buf, o, add + (int)(k * stride), t->ops[0], mstride, str_fmt(g->a, "%.*s[%u]", STR_ARG(val), k));
            }
            return;
        }
        default: {
            int n = tg_vec_size(g, type);
            const char* s = scalar_name(c, type);
            str_t ns = (n > 1) ? str_fmt(g->a, "%d", n) : STR("");
            str_t v = (s[0] == 'b') ? str_fmt(g->a, "(uint%.*s)(%.*s)", STR_ARG(ns), STR_ARG(val))
                    : (s[0] == 'u') ? val : str_fmt(g->a, "asuint(%.*s)", STR_ARG(val));
            tg_line(g, "%.*s.Store%.*s(%.*s, %.*s);", STR_ARG(buf), STR_ARG(ns), STR_ARG(off_str(c, o, add)), STR_ARG(v));
            return;
        }
    }
}

static const refl_sbuf_t* sbuf_of(hl_t* c, uint32_t ptr) {
    return refl_find_sbuf(&c->refl->bindings, tg_root_var(&c->g, ptr));
}

// --- expressions ---

static const refl_ub_t* ub_of_var(hl_t* c, uint32_t id) {
    const spv_inst_t* v = def(c, id);
    return (v && (v->op == SPV_OP_VARIABLE)) ? refl_find_ub(&c->refl->bindings, id) : 0;
}

static str_t ub_member(hl_t* c, const refl_ub_t* ub, int m) {
    uint32_t st = tg_pointee(&c->g, def(c, ub->var)->type)->id;
    return str_fmt(c->g.a, "%.*s_%.*s", STR_ARG(ub->inst_name), STR_ARG(tg_member_name(&c->g, st, m)));
}

// texture and sampler expressions of a (sampled) image value
static void tex_smp(hl_t* c, uint32_t id, str_t* tex, str_t* smp) {
    const spv_inst_t* i = def(c, id);
    if (i->op == SPV_OP_IMAGE) {
        i = def(c, i->ops[0]);
    }
    if (i->op == SPV_OP_SAMPLED_IMAGE) {
        *tex = arg(c, i->ops[0]);
        *smp = arg(c, i->ops[1]);
    } else {
        *tex = tg_value(&c->g, i->id).s;
        *smp = STR("INVALID");
    }
}

static const spv_inst_t* image_type_of(hl_t* c, uint32_t id) {
    const spv_inst_t* t = tg_type(&c->g, id);
    return (t && (t->op == SPV_OP_TYPE_SAMPLED_IMAGE)) ? def(c, t->ops[0]) : t;
}

static int coord_size(const spv_inst_t* it) {
    int n = (it->ops[1] == SPV_DIM_1D) ? 1 : ((it->ops[1] == SPV_DIM_3D) || (it->ops[1] == SPV_DIM_CUBE)) ? 3 : 2;
    return n + ((it->ops[3] != 0) ? 1 : 0);
}

// the first n components of a vector value
static str_t first_comps(hl_t* c, uint32_t id, int n) {
    if (tg_vec_size(&c->g, def(c, id)->type) == n) {
        return arg(c, id);
    }
    return str_fmt(c->g.a, "%.*s.%.*s", STR_ARG(tg_operand(&c->g, id, TG_PREC_POSTFIX)), n, "xyzw");
}

static tg_expr_t image_sample(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    bool dref = (i->op == SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) ||
                (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    bool proj = (i->op >= SPV_OP_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    tg_img_ops_t io = tg_image_ops(g, i, dref ? 3 : 2);
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    str_t tex, smp;
    tex_smp(c, i->ops[0], &tex, &smp);
    int n = coord_size(it);
    str_t coord, ref = dref ? arg(c, i->ops[2]) : STR("");
    if (proj) {
        str_t cs = tg_shared(g, i->ops[1], TG_PREC_POSTFIX);
        str_t q = str_fmt(g->a, "%.*s.%c", STR_ARG(cs), "xyzw"[n & 3]);
        coord = str_fmt(g->a, "%.*s.%.*s / %.*s", STR_ARG(cs), n, "xyzw", STR_ARG(q));
        if (dref) {
            ref = str_fmt(g->a, "%.*s / %.*s", STR_ARG(tg_operand(g, i->ops[2], TG_PREC_MUL)), STR_ARG(q));
        }
    } else {
        coord = first_comps(c, i->ops[1], n);
    }
    strbuf_t sb;
    sb_init(&sb, g->a);
    if (dref) {
        bool lod0 = io.lod || (i->op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
        sb_printf(&sb, "%.*s.%s(%.*s, %.*s, %.*s", STR_ARG(tex), lod0 ? "SampleCmpLevelZero" : "SampleCmp", STR_ARG(smp), STR_ARG(coord), STR_ARG(ref));
    } else {
        const char* fn = io.lod ? "SampleLevel" : io.dx ? "SampleGrad" : io.bias ? "SampleBias" : "Sample";
        sb_printf(&sb, "%.*s.%s(%.*s, %.*s", STR_ARG(tex), fn, STR_ARG(smp), STR_ARG(coord));
        if (io.lod) {
            sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.lod)));
        } else if (io.dx) {
            sb_printf(&sb, ", %.*s, %.*s", STR_ARG(arg(c, io.dx)), STR_ARG(arg(c, io.dy)));
        } else if (io.bias) {
            sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.bias)));
        }
    }
    if (io.offset) {
        sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

// number of components of a storage image format
static int format_comps(uint32_t format) {
    const char* n = spv_image_format_name(format);
    if (!n || (strncmp(n, "rgba", 4) == 0) || (strncmp(n, "rgb", 3) == 0)) {
        return 4;
    }
    return (strncmp(n, "rg", 2) == 0) ? 2 : 1;
}

static int image_comps(hl_t* c, uint32_t img) {
    const refl_simg_t* si = refl_find_simg(&c->refl->bindings, tg_root_var(&c->g, img));
    return si ? format_comps(si->format) : 4;
}

static tg_expr_t image_op(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    str_t tex, smp;
    switch (i->op) {
        case SPV_OP_IMAGE_FETCH: {
            tg_img_ops_t io = tg_image_ops(g, i, 2);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            tex_smp(c, i->ops[0], &tex, &smp);
            str_t off = io.offset ? str_fmt(g->a, ", %.*s", STR_ARG(arg(c, io.offset))) : STR("");
            if (io.sample) {
                return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.Load(%.*s, %.*s%.*s)", STR_ARG(tex), STR_ARG(arg(c, i->ops[1])), STR_ARG(arg(c, io.sample)), STR_ARG(off));
            }
            int n = coord_size(it) + 1;
            str_t lod = io.lod ? arg(c, io.lod) : STR("0");
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.Load(int%d(%.*s, %.*s)%.*s)", STR_ARG(tex), n, STR_ARG(arg(c, i->ops[1])), STR_ARG(lod), STR_ARG(off));
        }
        case SPV_OP_IMAGE_GATHER:
        case SPV_OP_IMAGE_DREF_GATHER: {
            need(c, "textureGather", c->sm5);
            tg_img_ops_t io = tg_image_ops(g, i, 3);
            tex_smp(c, i->ops[0], &tex, &smp);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            str_t coord = first_comps(c, i->ops[1], coord_size(it));
            strbuf_t sb;
            sb_init(&sb, g->a);
            if (i->op == SPV_OP_IMAGE_DREF_GATHER) {
                sb_printf(&sb, "%.*s.GatherCmp(%.*s, %.*s, %.*s", STR_ARG(tex), STR_ARG(smp), STR_ARG(coord), STR_ARG(arg(c, i->ops[2])));
            } else {
                uint32_t comp = 0;
                tg_const_u32(g, i->ops[2], &comp);
                static const char* names[] = { "Red", "Green", "Blue", "Alpha" };
                sb_printf(&sb, "%.*s.Gather%s(%.*s, %.*s", STR_ARG(tex), names[comp & 3], STR_ARG(smp), STR_ARG(coord));
            }
            if (io.offset) {
                sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        case SPV_OP_IMAGE_READ: {
            str_t v = str_fmt(g->a, "%.*s[%.*s]", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)), STR_ARG(arg(c, i->ops[1])));
            int n = image_comps(c, i->ops[0]);
            if (n == 4) {
                return tg_mk(v, TG_PREC_POSTFIX);
            }
            const char* s = scalar_name(c, i->type);
            const char* one = (s[0] == 'f') ? "1.0" : (s[0] == 'u') ? "1u" : "1";
            const char* zero = (s[0] == 'f') ? "0.0" : (s[0] == 'u') ? "0u" : "0";
            if (n == 2) {
                return tg_fmt(g, TG_PREC_POSTFIX, "%s4(%.*s, %s, %s)", s, STR_ARG(v), zero, one);
            }
            return tg_fmt(g, TG_PREC_POSTFIX, "%s4(%.*s, %s, %s, %s)", s, STR_ARG(v), zero, zero, one);
        }
        case SPV_OP_IMAGE_QUERY_LOD: {
            need(c, "textureQueryLod", c->sm5);
            tex_smp(c, i->ops[0], &tex, &smp);
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.CalculateLevelOfDetail(%.*s, %.*s).xx", STR_ARG(tex), STR_ARG(smp), STR_ARG(arg(c, i->ops[1])));
        }
        default:
            return image_sample(c, i);
    }
}

// textureSize, imageSize, textureQueryLevels, textureSamples: GetDimensions
static void image_query(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    str_t tex, smp;
    tex_smp(c, i->ops[0], &tex, &smp);
    bool ms = it->ops[4] != 0;
    bool storage = it->ops[5] == 2;
    bool mip = !ms && !storage;
    int n = coord_size(it);
    if (it->ops[1] == SPV_DIM_CUBE) {
        n--;    // cube: width and height
    }
    strbuf_t sb;
    sb_init(&sb, g->a);
    if (mip) {
        str_t lod = (i->op == SPV_OP_IMAGE_QUERY_SIZE_LOD) ? arg(c, i->ops[1]) : STR("0");
        sb_printf(&sb, "%.*s, ", STR_ARG(lod));
    }
    static const char* dims[] = { "_w", "_h", "_d" };
    for (int k = 0; k < n; k++) {
        sb_printf(&sb, "%s%s", k ? ", " : "", dims[k]);
    }
    if (mip || ms) {
        sb_puts(&sb, ", _n");
    }
    str_t val;
    if ((i->op == SPV_OP_IMAGE_QUERY_LEVELS) || (i->op == SPV_OP_IMAGE_QUERY_SAMPLES)) {
        val = STR("int(_n)");
    } else {
        int rn = tg_vec_size(g, i->type);
        val = (rn == 1) ? STR("int(_w)") : str_fmt(g->a, "int%d(%s)", rn, (rn == 2) ? "_w, _h" : "_w, _h, _d");
    }
    str_t name = tg_custom_decl(g, i, STR(""));
    tg_line(g, "{ uint _w, _h, _d, _n; %.*s.GetDimensions(%.*s); %.*s = %.*s; }", STR_ARG(tex), STR_ARG(sb_str(&sb)), STR_ARG(name), STR_ARG(val));
}

typedef struct {
    uint16_t op;
    const char* name;
} ext_func_t;

static tg_expr_t ext_inst(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    static const ext_func_t funcs[] = {
        { SPV_GLSL_ROUND, "round" }, { SPV_GLSL_ROUND_EVEN, "round" }, { SPV_GLSL_TRUNC, "trunc" }, { SPV_GLSL_F_ABS, "abs" },
        { SPV_GLSL_S_ABS, "abs" }, { SPV_GLSL_S_SIGN, "sign" }, { SPV_GLSL_FLOOR, "floor" }, { SPV_GLSL_CEIL, "ceil" },
        { SPV_GLSL_FRACT, "frac" }, { SPV_GLSL_RADIANS, "radians" }, { SPV_GLSL_DEGREES, "degrees" }, { SPV_GLSL_SIN, "sin" },
        { SPV_GLSL_COS, "cos" }, { SPV_GLSL_TAN, "tan" }, { SPV_GLSL_ASIN, "asin" }, { SPV_GLSL_ACOS, "acos" },
        { SPV_GLSL_ATAN, "atan" }, { SPV_GLSL_SINH, "sinh" }, { SPV_GLSL_COSH, "cosh" }, { SPV_GLSL_TANH, "tanh" },
        { SPV_GLSL_ATAN2, "atan2" }, { SPV_GLSL_POW, "pow" }, { SPV_GLSL_EXP, "exp" }, { SPV_GLSL_LOG, "log" },
        { SPV_GLSL_EXP2, "exp2" }, { SPV_GLSL_LOG2, "log2" }, { SPV_GLSL_SQRT, "sqrt" }, { SPV_GLSL_INVERSE_SQRT, "rsqrt" },
        { SPV_GLSL_DETERMINANT, "determinant" }, { SPV_GLSL_F_MIN, "min" }, { SPV_GLSL_U_MIN, "min" }, { SPV_GLSL_S_MIN, "min" },
        { SPV_GLSL_F_MAX, "max" }, { SPV_GLSL_U_MAX, "max" }, { SPV_GLSL_S_MAX, "max" }, { SPV_GLSL_F_CLAMP, "clamp" },
        { SPV_GLSL_U_CLAMP, "clamp" }, { SPV_GLSL_S_CLAMP, "clamp" }, { SPV_GLSL_F_MIX, "lerp" }, { SPV_GLSL_STEP, "step" },
        { SPV_GLSL_SMOOTH_STEP, "smoothstep" }, { SPV_GLSL_FMA, "mad" }, { SPV_GLSL_LDEXP, "ldexp" }, { SPV_GLSL_LENGTH, "length" },
        { SPV_GLSL_DISTANCE, "distance" }, { SPV_GLSL_CROSS, "cross" }, { SPV_GLSL_NORMALIZE, "normalize" },
        { SPV_GLSL_FACE_FORWARD, "faceforward" }, { SPV_GLSL_REFLECT, "reflect" }, { SPV_GLSL_REFRACT, "refract" },
        { SPV_GLSL_FIND_I_LSB, "firstbitlow" }, { SPV_GLSL_FIND_S_MSB, "firstbithigh" }, { SPV_GLSL_FIND_U_MSB, "firstbithigh" },
    };
    uint32_t op = i->ops[1];
    if (op == SPV_GLSL_F_SIGN) {
        // HLSL sign() returns int
        return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(sign(%.*s))", STR_ARG(base_name(c, i->type)), STR_ARG(arg(c, i->ops[2])));
    }
    if (op == SPV_GLSL_PACK_HALF_2X16) {
        str_t v = tg_shared(g, i->ops[2], TG_PREC_POSTFIX);
        return tg_fmt(g, TG_PREC_BOR, "f32tof16(%.*s.x) | (f32tof16(%.*s.y) << 16u)", STR_ARG(v), STR_ARG(v));
    }
    if (op == SPV_GLSL_UNPACK_HALF_2X16) {
        str_t v = tg_shared(g, i->ops[2], TG_PREC_SHIFT);
        return tg_fmt(g, TG_PREC_POSTFIX, "f16tof32(uint2(%.*s & 0xffffu, %.*s >> 16u))", STR_ARG(v), STR_ARG(v));
    }
    for (int k = 0; k < SKCC_COUNTOF(funcs); k++) {
        if (funcs[k].op == op) {
            return tg_call(g, funcs[k].name, &i->ops[2], i->num_ops - 2);
        }
    }
    // pack and unpack functions: integer math
    static const struct {
        uint16_t op;
        const char* fmt;    // %1$ is the argument
    } packs[] = {
        { SPV_GLSL_UNPACK_UNORM_4X8, "float4($ & 0xffu, ($ >> 8u) & 0xffu, ($ >> 16u) & 0xffu, $ >> 24u) / 255.0" },
        { SPV_GLSL_UNPACK_SNORM_4X8, "clamp(float4(int4($ << 24u, $ << 16u, $ << 8u, $) >> 24) / 127.0, -1.0, 1.0)" },
        { SPV_GLSL_UNPACK_UNORM_2X16, "float2($ & 0xffffu, $ >> 16u) / 65535.0" },
        { SPV_GLSL_UNPACK_SNORM_2X16, "clamp(float2(int2($ << 16u, $) >> 16) / 32767.0, -1.0, 1.0)" },
        { SPV_GLSL_PACK_UNORM_4X8, "dot(uint4(round(saturate($) * 255.0)), uint4(1u, 256u, 65536u, 16777216u))" },
        { SPV_GLSL_PACK_SNORM_4X8, "dot(uint4(int4(round(clamp($, -1.0, 1.0) * 127.0)) & 0xff), uint4(1u, 256u, 65536u, 16777216u))" },
        { SPV_GLSL_PACK_UNORM_2X16, "dot(uint2(round(saturate($) * 65535.0)), uint2(1u, 65536u))" },
        { SPV_GLSL_PACK_SNORM_2X16, "dot(uint2(int2(round(clamp($, -1.0, 1.0) * 32767.0)) & 0xffff), uint2(1u, 65536u))" },
    };
    for (int k = 0; k < SKCC_COUNTOF(packs); k++) {
        if (packs[k].op == op) {
            str_t a = tg_shared(g, i->ops[2], TG_PREC_UNARY);
            strbuf_t sb;
            sb_init(&sb, g->a);
            for (const char* f = packs[k].fmt; *f; f++) {
                if (*f == '$') {
                    sb_put(&sb, a);
                } else {
                    sb_putc(&sb, *f);
                }
            }
            return tg_mk(sb_str(&sb), TG_PREC_MUL);
        }
    }
    const char* name = "this GLSL.std.450 function";
    switch (op) {
        case SPV_GLSL_ASINH: name = "asinh"; break;
        case SPV_GLSL_ACOSH: name = "acosh"; break;
        case SPV_GLSL_ATANH: name = "atanh"; break;
        case SPV_GLSL_MATRIX_INVERSE: name = "inverse"; break;
        case SPV_GLSL_INTERPOLATE_AT_CENTROID:
        case SPV_GLSL_INTERPOLATE_AT_SAMPLE:
        case SPV_GLSL_INTERPOLATE_AT_OFFSET: name = "interpolateAt functions"; break;
        default: name = "packing functions"; break;
    }
    need(c, name, false);
    return tg_mk(STR("0"), TG_PREC_PRIMARY);
}

static const char* atomic_name(uint16_t op) {
    switch (op) {
        case SPV_OP_ATOMIC_EXCHANGE: return "Exchange";
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE: return "CompareExchange";
        case SPV_OP_ATOMIC_I_ADD: return "Add";
        case SPV_OP_ATOMIC_S_MIN:
        case SPV_OP_ATOMIC_U_MIN: return "Min";
        case SPV_OP_ATOMIC_S_MAX:
        case SPV_OP_ATOMIC_U_MAX: return "Max";
        case SPV_OP_ATOMIC_AND: return "And";
        case SPV_OP_ATOMIC_OR: return "Or";
        case SPV_OP_ATOMIC_XOR: return "Xor";
        default: return 0;
    }
}

static void atomic(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    str_t vals = (i->op == SPV_OP_ATOMIC_COMPARE_EXCHANGE) ? str_fmt(g->a, "%.*s, %.*s", STR_ARG(arg(c, i->ops[5])), STR_ARG(arg(c, i->ops[4])))
                                                            : arg(c, i->ops[3]);
    const spv_inst_t* p = def(c, i->ops[0]);
    const refl_sbuf_t* sb = sbuf_of(c, i->ops[0]);
    str_t name = tg_custom_decl(g, i, STR(""));
    if (sb) {
        boff_t o;
        uint32_t ms;
        buf_offset(c, i->ops[0], sb->var, &o, &ms);
        tg_line(g, "%.*s.Interlocked%s(%.*s, %.*s, %.*s);", STR_ARG(sb->inst_name), atomic_name(i->op), STR_ARG(off_str(c, &o, 0)), STR_ARG(vals), STR_ARG(name));
    } else if (p->op == SPV_OP_IMAGE_TEXEL_POINTER) {
        tg_line(g, "Interlocked%s(%.*s[%.*s], %.*s, %.*s);", atomic_name(i->op), STR_ARG(tg_operand(g, p->ops[0], TG_PREC_POSTFIX)), STR_ARG(arg(c, p->ops[1])),
            STR_ARG(vals), STR_ARG(name));
    } else {
        tg_line(g, "Interlocked%s(%.*s, %.*s, %.*s);", atomic_name(i->op), STR_ARG(arg(c, i->ops[0])), STR_ARG(vals), STR_ARG(name));
    }
}

static tg_expr_t shuffle(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    int n0 = tg_vec_size(g, def(c, i->ops[0])->type);
    int num = i->num_ops - 2;
    bool from0 = true, from1 = true;
    for (int k = 0; k < num; k++) {
        uint32_t s = i->ops[2 + k];
        from0 &= (s < (uint32_t)n0);
        from1 &= (s >= (uint32_t)n0) && (s != 0xFFFFFFFFu);
    }
    if (from0 || from1) {
        uint32_t src = from0 ? i->ops[0] : i->ops[1];
        char sw[5] = { 0 };
        bool identity = (num == tg_vec_size(g, def(c, src)->type));
        for (int k = 0; k < num; k++) {
            uint32_t s = i->ops[2 + k] - (from0 ? 0 : (uint32_t)n0);
            sw[k] = "xyzw"[s & 3];
            identity &= (s == (uint32_t)k);
        }
        if (identity) {
            return tg_value(g, src);
        }
        return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.%s", STR_ARG(tg_operand(g, src, TG_PREC_POSTFIX)), sw);
    }
    str_t src_s[2] = { tg_shared(g, i->ops[0], TG_PREC_POSTFIX), tg_shared(g, i->ops[1], TG_PREC_POSTFIX) };
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(base_name(c, i->type)));
    for (int k = 0; k < num; k++) {
        uint32_t s = i->ops[2 + k];
        bool second = (s != 0xFFFFFFFFu) && (s >= (uint32_t)n0);
        uint32_t comp = (s == 0xFFFFFFFFu) ? 0 : second ? (s - (uint32_t)n0) : s;
        sb_printf(&sb, "%s%.*s.%s", k ? ", " : "", STR_ARG(src_s[second ? 1 : 0]), tg_comp_name(comp));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

static tg_expr_t bitcast(hl_t* c, const spv_inst_t* i) {
    const char* s = scalar_name(c, i->type);
    const char* fn = (s[0] == 'f') ? "asfloat" : (s[0] == 'i') ? "asint" : "asuint";
    return tg_call1(&c->g, fn, i->ops[0]);
}

static tg_expr_t shift_right(hl_t* c, const spv_inst_t* i, bool arith) {
    tg_t* g = &c->g;
    uint32_t t = def(c, i->ops[0])->type;
    if (tg_is_signed(g, t) == arith) {
        return tg_binop(g, i, ">>", TG_PREC_SHIFT);
    }
    // shift with the other signedness
    int n = tg_vec_size(g, t);
    str_t ns = (n > 1) ? str_fmt(g->a, "%d", n) : STR("");
    const char* to = arith ? "int" : "uint";
    const char* back = arith ? "uint" : "int";
    return tg_fmt(g, TG_PREC_POSTFIX, "%s%.*s(%s%.*s(%.*s) >> %.*s)", back, STR_ARG(ns), to, STR_ARG(ns), STR_ARG(arg(c, i->ops[0])),
        STR_ARG(tg_operand(g, i->ops[1], TG_PREC_SHIFT + 1)));
}

static tg_expr_t outer_product(hl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    // transposed: row k is a * b[k]
    str_t a = tg_shared(g, i->ops[0], TG_PREC_MUL);
    str_t b = tg_shared(g, i->ops[1], TG_PREC_POSTFIX);
    int n = tg_vec_size(g, def(c, i->ops[1])->type);
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(base_name(c, i->type)));
    for (int k = 0; k < n; k++) {
        sb_printf(&sb, "%s%.*s * %.*s.%s", k ? ", " : "", STR_ARG(a), STR_ARG(b), tg_comp_name((uint32_t)k));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

static tg_expr_t expr(tg_t* g, const spv_inst_t* i) {
    hl_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_LOAD: {
            const refl_sbuf_t* sb = sbuf_of(c, i->ops[0]);
            if (sb) {
                boff_t o;
                uint32_t ms;
                uint32_t type = buf_offset(c, i->ops[0], sb->var, &o, &ms);
                return tg_mk(buf_load(c, sb->inst_name, &o, 0, type, ms), TG_PREC_POSTFIX);
            }
            return tg_value(g, i->ops[0]);
        }
        case SPV_OP_ACCESS_CHAIN: {
            const refl_ub_t* ub = ub_of_var(c, i->ops[0]);
            uint32_t type = tg_pointee(g, def(c, i->ops[0])->type)->id;
            if (ub) {
                // cbuffer members are globals: "<inst>_<member>"
                uint32_t m = 0;
                tg_const_u32(g, i->ops[1], &m);
                type = def(c, type)->ops[m];
                return tg_mk(tg_access(g, ub_member(c, ub, (int)m), &type, &i->ops[2], i->num_ops - 2, false), TG_PREC_POSTFIX);
            }
            return tg_mk(tg_access(g, tg_operand(g, i->ops[0], TG_PREC_POSTFIX), &type, &i->ops[1], i->num_ops - 1, false), TG_PREC_POSTFIX);
        }
        case SPV_OP_COMPOSITE_EXTRACT: {
            uint32_t type = def(c, i->ops[0])->type;
            return tg_mk(tg_access(g, tg_operand(g, i->ops[0], TG_PREC_POSTFIX), &type, &i->ops[1], i->num_ops - 1, true), TG_PREC_POSTFIX);
        }
        case SPV_OP_COMPOSITE_CONSTRUCT:
            return tg_call(g, base_name(c, i->type).ptr, i->ops, i->num_ops);
        case SPV_OP_VECTOR_EXTRACT_DYNAMIC:
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s[%.*s]", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)), STR_ARG(arg(c, i->ops[1])));
        case SPV_OP_VECTOR_SHUFFLE:
            return shuffle(c, i);
        case SPV_OP_COPY_OBJECT:
            return tg_value(g, i->ops[0]);
        case SPV_OP_TRANSPOSE:
            return tg_call1(g, "transpose", i->ops[0]);
        case SPV_OP_SAMPLED_IMAGE:
        case SPV_OP_IMAGE:
            return tg_value(g, i->ops[0]);
        case SPV_OP_CONVERT_F_TO_U:
        case SPV_OP_CONVERT_F_TO_S:
        case SPV_OP_CONVERT_S_TO_F:
        case SPV_OP_CONVERT_U_TO_F:
        case SPV_OP_F_CONVERT:
            return tg_call1(g, base_name(c, i->type).ptr, i->ops[0]);
        case SPV_OP_BITCAST:
            return bitcast(c, i);
        case SPV_OP_S_NEGATE:
        case SPV_OP_F_NEGATE:
            return tg_fmt(g, TG_PREC_UNARY, "-%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
        case SPV_OP_NOT:
            return tg_fmt(g, TG_PREC_UNARY, "~%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
        case SPV_OP_LOGICAL_NOT:
            return tg_fmt(g, TG_PREC_UNARY, "!%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
        case SPV_OP_I_ADD:
        case SPV_OP_F_ADD:
            return tg_binop(g, i, "+", TG_PREC_ADD);
        case SPV_OP_I_SUB:
        case SPV_OP_F_SUB:
            return tg_binop(g, i, "-", TG_PREC_ADD);
        case SPV_OP_I_MUL:
        case SPV_OP_F_MUL:
        case SPV_OP_VECTOR_TIMES_SCALAR:
        case SPV_OP_MATRIX_TIMES_SCALAR:
            return tg_binop(g, i, "*", TG_PREC_MUL);
        case SPV_OP_VECTOR_TIMES_MATRIX:
        case SPV_OP_MATRIX_TIMES_VECTOR:
        case SPV_OP_MATRIX_TIMES_MATRIX:
            return tg_call2(g, "mul", i->ops[1], i->ops[0]);
        case SPV_OP_U_DIV:
        case SPV_OP_S_DIV:
        case SPV_OP_F_DIV:
            return tg_binop(g, i, "/", TG_PREC_MUL);
        case SPV_OP_U_MOD:
        case SPV_OP_S_REM:
        case SPV_OP_S_MOD:
            return tg_binop(g, i, "%", TG_PREC_MUL);
        case SPV_OP_F_REM:
            return tg_call2(g, "fmod", i->ops[0], i->ops[1]);
        case SPV_OP_F_MOD: {
            // GLSL mod(): a - b * floor(a / b)
            str_t a = tg_shared(g, i->ops[0], TG_PREC_MUL);
            str_t b = tg_shared(g, i->ops[1], TG_PREC_MUL + 1);
            return tg_fmt(g, TG_PREC_ADD, "%.*s - %.*s * floor(%.*s / %.*s)", STR_ARG(a), STR_ARG(b), STR_ARG(a), STR_ARG(b));
        }
        case SPV_OP_DOT:
            return tg_call2(g, "dot", i->ops[0], i->ops[1]);
        case SPV_OP_OUTER_PRODUCT:
            return outer_product(c, i);
        case SPV_OP_ANY:
            return tg_call1(g, "any", i->ops[0]);
        case SPV_OP_ALL:
            return tg_call1(g, "all", i->ops[0]);
        case SPV_OP_IS_NAN:
            return tg_call1(g, "isnan", i->ops[0]);
        case SPV_OP_IS_INF:
            return tg_call1(g, "isinf", i->ops[0]);
        case SPV_OP_LOGICAL_EQUAL:
        case SPV_OP_I_EQUAL:
        case SPV_OP_F_ORD_EQUAL:
            return tg_binop(g, i, "==", TG_PREC_EQ);
        case SPV_OP_LOGICAL_NOT_EQUAL:
        case SPV_OP_I_NOT_EQUAL:
        case SPV_OP_F_ORD_NOT_EQUAL:
        case SPV_OP_F_UNORD_NOT_EQUAL:
            return tg_binop(g, i, "!=", TG_PREC_EQ);
        case SPV_OP_LOGICAL_OR:
            return tg_binop(g, i, "||", TG_PREC_LOR);
        case SPV_OP_LOGICAL_AND:
            return tg_binop(g, i, "&&", TG_PREC_LAND);
        case SPV_OP_SELECT:
            return tg_fmt(g, TG_PREC_TERNARY, "%.*s ? %.*s : %.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_LOR)),
                STR_ARG(tg_operand(g, i->ops[1], TG_PREC_ASSIGN)), STR_ARG(tg_operand(g, i->ops[2], TG_PREC_TERNARY)));
        case SPV_OP_U_GREATER_THAN:
        case SPV_OP_S_GREATER_THAN:
        case SPV_OP_F_ORD_GREATER_THAN:
            return tg_binop(g, i, ">", TG_PREC_REL);
        case SPV_OP_U_GREATER_THAN_EQUAL:
        case SPV_OP_S_GREATER_THAN_EQUAL:
        case SPV_OP_F_ORD_GREATER_THAN_EQUAL:
            return tg_binop(g, i, ">=", TG_PREC_REL);
        case SPV_OP_U_LESS_THAN:
        case SPV_OP_S_LESS_THAN:
        case SPV_OP_F_ORD_LESS_THAN:
            return tg_binop(g, i, "<", TG_PREC_REL);
        case SPV_OP_U_LESS_THAN_EQUAL:
        case SPV_OP_S_LESS_THAN_EQUAL:
        case SPV_OP_F_ORD_LESS_THAN_EQUAL:
            return tg_binop(g, i, "<=", TG_PREC_REL);
        case SPV_OP_SHIFT_LEFT_LOGICAL:
            return tg_binop(g, i, "<<", TG_PREC_SHIFT);
        case SPV_OP_SHIFT_RIGHT_LOGICAL:
            return shift_right(c, i, false);
        case SPV_OP_SHIFT_RIGHT_ARITHMETIC:
            return shift_right(c, i, true);
        case SPV_OP_BITWISE_OR:
            return tg_binop(g, i, "|", TG_PREC_BOR);
        case SPV_OP_BITWISE_XOR:
            return tg_binop(g, i, "^", TG_PREC_BXOR);
        case SPV_OP_BITWISE_AND:
            return tg_binop(g, i, "&", TG_PREC_BAND);
        case SPV_OP_BIT_REVERSE:
            return tg_call1(g, "reversebits", i->ops[0]);
        case SPV_OP_BIT_COUNT:
            return tg_call1(g, "countbits", i->ops[0]);
        case SPV_OP_DPDX:
            return tg_call1(g, "ddx", i->ops[0]);
        case SPV_OP_DPDY:
            return tg_call1(g, "ddy", i->ops[0]);
        case SPV_OP_DPDX_FINE:
        case SPV_OP_DPDX_COARSE:
        case SPV_OP_DPDY_FINE:
        case SPV_OP_DPDY_COARSE: {
            need(c, "fine and coarse derivatives", c->sm5);
            bool x = (i->op == SPV_OP_DPDX_FINE) || (i->op == SPV_OP_DPDX_COARSE);
            bool fine = (i->op == SPV_OP_DPDX_FINE) || (i->op == SPV_OP_DPDY_FINE);
            return tg_call1(g, x ? (fine ? "ddx_fine" : "ddx_coarse") : (fine ? "ddy_fine" : "ddy_coarse"), i->ops[0]);
        }
        case SPV_OP_FWIDTH:
        case SPV_OP_FWIDTH_FINE:
        case SPV_OP_FWIDTH_COARSE:
            return tg_call1(g, "fwidth", i->ops[0]);
        case SPV_OP_EXT_INST:
            return ext_inst(c, i);
        case SPV_OP_VARIABLE:
            return tg_mk(tg_name(g, i->id), TG_PREC_PRIMARY);
        case SPV_OP_IMAGE_TEXEL_POINTER:
            return tg_mk(STR("INVALID"), TG_PREC_PRIMARY);
        case SPV_OP_BIT_FIELD_INSERT:
        case SPV_OP_BIT_FIELD_S_EXTRACT:
        case SPV_OP_BIT_FIELD_U_EXTRACT:
            need(c, "bitfieldInsert and bitfieldExtract", false);
            return tg_mk(STR("0"), TG_PREC_PRIMARY);
        default:
            if ((i->op >= SPV_OP_IMAGE_SAMPLE_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_QUERY_SAMPLES)) {
                return image_op(c, i);
            }
            tg_error(g, "internal error: %s in HLSL output", spv_op_name(i->op));
            return tg_mk(STR("0"), TG_PREC_PRIMARY);
    }
}

// --- statements ---

static bool is_query(uint16_t op) {
    return (op == SPV_OP_IMAGE_QUERY_SIZE_LOD) || (op == SPV_OP_IMAGE_QUERY_SIZE) || (op == SPV_OP_IMAGE_QUERY_LEVELS) || (op == SPV_OP_IMAGE_QUERY_SAMPLES);
}

static int kind(tg_t* g, const spv_inst_t* i) {
    hl_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_COMPOSITE_INSERT:
        case SPV_OP_VECTOR_INSERT_DYNAMIC:
        case SPV_OP_I_ADD_CARRY:
        case SPV_OP_I_SUB_BORROW:
        case SPV_OP_U_MUL_EXTENDED:
        case SPV_OP_S_MUL_EXTENDED:
        case SPV_OP_ARRAY_LENGTH:
            return TG_CUSTOM;
        case SPV_OP_COMPOSITE_CONSTRUCT:
            return is_aggregate(c, i->type) ? TG_CUSTOM : -1;
        case SPV_OP_LOAD:
            return (is_aggregate(c, i->type) && sbuf_of(c, i->ops[0])) ? TG_CUSTOM : -1;
        case SPV_OP_EXT_INST:
            return ((i->ops[1] == SPV_GLSL_MODF_STRUCT) || (i->ops[1] == SPV_GLSL_FREXP_STRUCT)) ? TG_CUSTOM : -1;
        default:
            return (atomic_name(i->op) || is_query(i->op)) ? TG_CUSTOM : -1;
    }
}

static void stmt(tg_t* g, const spv_inst_t* i) {
    hl_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_STORE: {
            uint32_t root = tg_root_var(g, i->ops[0]);
            if (tg_builtin(g, root) == SPV_BUILTIN_POINT_SIZE) {
                return;     // no point size in D3D11
            }
            const refl_sbuf_t* sb = sbuf_of(c, i->ops[0]);
            if (sb) {
                boff_t o;
                uint32_t ms;
                uint32_t type = buf_offset(c, i->ops[0], sb->var, &o, &ms);
                buf_store(c, sb->inst_name, &o, 0, type, ms, tg_shared(g, i->ops[1], TG_PREC_POSTFIX));
                return;
            }
            str_t p = tg_value(g, i->ops[0]).s;
            tg_line(g, "%.*s = %.*s;", STR_ARG(p), STR_ARG(arg(c, i->ops[1])));
            return;
        }
        case SPV_OP_IMAGE_WRITE: {
            int n = image_comps(c, i->ops[0]);
            str_t v = (n == 4) ? arg(c, i->ops[2]) : str_fmt(g->a, "%.*s.%.*s", STR_ARG(tg_operand(g, i->ops[2], TG_PREC_POSTFIX)), n, "xyzw");
            tg_line(g, "%.*s[%.*s] = %.*s;", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)), STR_ARG(arg(c, i->ops[1])), STR_ARG(v));
            return;
        }
        case SPV_OP_CONTROL_BARRIER:
            tg_line(g, "GroupMemoryBarrierWithGroupSync();");
            return;
        case SPV_OP_MEMORY_BARRIER: {
            uint32_t sem = 0;
            tg_const_u32(g, i->ops[1], &sem);
            uint32_t mem = sem & (SPV_SEM_UNIFORM_MEMORY | SPV_SEM_WORKGROUP_MEMORY | SPV_SEM_IMAGE_MEMORY);
            if (mem == SPV_SEM_WORKGROUP_MEMORY) {
                tg_line(g, "GroupMemoryBarrier();");
            } else if (!(mem & SPV_SEM_WORKGROUP_MEMORY)) {
                tg_line(g, "DeviceMemoryBarrier();");
            } else {
                tg_line(g, "AllMemoryBarrier();");
            }
            return;
        }
        case SPV_OP_COMPOSITE_INSERT: {
            str_t name = tg_custom_decl(g, i, arg(c, i->ops[1]));
            uint32_t type = i->type;
            tg_line(g, "%.*s = %.*s;", STR_ARG(tg_access(g, name, &type, &i->ops[2], i->num_ops - 2, true)), STR_ARG(arg(c, i->ops[0])));
            return;
        }
        case SPV_OP_VECTOR_INSERT_DYNAMIC: {
            str_t name = tg_custom_decl(g, i, arg(c, i->ops[0]));
            tg_line(g, "%.*s[%.*s] = %.*s;", STR_ARG(name), STR_ARG(arg(c, i->ops[2])), STR_ARG(arg(c, i->ops[1])));
            return;
        }
        case SPV_OP_COMPOSITE_CONSTRUCT: {
            // arrays and structs: no constructor, one assignment per element
            str_t name = tg_custom_decl(g, i, STR(""));
            const spv_inst_t* t = def(c, i->type);
            for (int k = 0; k < i->num_ops; k++) {
                str_t e = (t->op == SPV_OP_TYPE_STRUCT) ? str_fmt(g->a, "%.*s.%.*s", STR_ARG(name), STR_ARG(tg_member_name(g, t->id, k)))
                                                         : str_fmt(g->a, "%.*s[%d]", STR_ARG(name), k);
                tg_line(g, "%.*s = %.*s;", STR_ARG(e), STR_ARG(arg(c, i->ops[k])));
            }
            return;
        }
        case SPV_OP_LOAD: {
            const refl_sbuf_t* sb = sbuf_of(c, i->ops[0]);
            boff_t o;
            uint32_t ms;
            uint32_t type = buf_offset(c, i->ops[0], sb->var, &o, &ms);
            buf_load_into(c, tg_custom_decl(g, i, STR("")), sb->inst_name, &o, 0, type, ms);
            return;
        }
        case SPV_OP_ARRAY_LENGTH: {
            const refl_sbuf_t* sb = sbuf_of(c, i->ops[0]);
            uint32_t st = tg_pointee(g, def(c, i->ops[0])->type)->id;
            uint32_t off = 0, stride = 4;
            tg_member_deco(g, st, (int)i->ops[1], SPV_DECO_OFFSET, &off);
            tg_deco(g, def(c, st)->ops[i->ops[1]], SPV_DECO_ARRAY_STRIDE, &stride);
            str_t n = tg_custom_decl(g, i, STR(""));
            tg_line(g, "%.*s.GetDimensions(%.*s);", STR_ARG(sb ? sb->inst_name : STR("INVALID")), STR_ARG(n));
            tg_line(g, "%.*s = (%.*s - %uu) / %uu;", STR_ARG(n), STR_ARG(n), off, stride);
            return;
        }
        case SPV_OP_EXT_INST: {
            str_t n = tg_custom_decl(g, i, STR(""));
            if (i->ops[1] == SPV_GLSL_MODF_STRUCT) {
                tg_line(g, "%.*s._m0 = modf(%.*s, %.*s._m1);", STR_ARG(n), STR_ARG(arg(c, i->ops[2])), STR_ARG(n));
            } else {
                // HLSL frexp() gives a float exponent
                int vn = tg_vec_size(g, i->ops[2] ? def(c, i->ops[2])->type : 0);
                str_t ft = (vn > 1) ? str_fmt(g->a, "float%d", vn) : STR("float");
                tg_line(g, "{ %.*s _e; %.*s._m0 = frexp(%.*s, _e); %.*s._m1 = _e; }", STR_ARG(ft), STR_ARG(n), STR_ARG(arg(c, i->ops[2])), STR_ARG(n));
            }
            return;
        }
        default:
            if (atomic_name(i->op)) {
                atomic(c, i);
            } else if (is_query(i->op)) {
                image_query(c, i);
            } else {
                need(c, spv_op_name(i->op), false);
            }
            return;
    }
}

static void before_return(tg_t* g) {
    hl_t* c = CTX(g);
    if (c->mask_out.len > 0) {
        tg_line(g, "stage_output.%.*s = uint(%.*s[0]);", STR_ARG(c->mask_out), STR_ARG(c->mask_out));
    }
    if ((c->stage != STAGE_VS) || !c->pos_var) {
        return;
    }
    if (c->opts & INPUT_OPT_FIXUP_CLIPSPACE) {
        tg_line(g, "stage_output.gl_Position.z = (stage_output.gl_Position.z + stage_output.gl_Position.w) * 0.5;");
    }
    if (c->opts & INPUT_OPT_FLIP_VERT_Y) {
        tg_line(g, "stage_output.gl_Position.y = -stage_output.gl_Position.y;");
    }
}

static void prologue(tg_t* g) {
    hl_t* c = CTX(g);
    if (c->has_out) {
        tg_line(g, "skcc_output stage_output = (skcc_output)0;");
    }
    if (c->coord_var) {
        tg_line(g, "stage_input.gl_FragCoord.w = 1.0 / stage_input.gl_FragCoord.w;");
    }
    if (c->mask_in.len > 0) {
        tg_line(g, "int %.*s[1] = { int(stage_input.%.*s) };", STR_ARG(c->mask_in), STR_ARG(c->mask_in));
    }
    if (c->mask_out.len > 0) {
        tg_line(g, "int %.*s[1] = { -1 };", STR_ARG(c->mask_out));
    }
}

static bool reserved(str_t s) {
    static const char* words[] = {
        "asm", "asm_fragment", "BlendState", "break", "Buffer", "ByteAddressBuffer", "case", "cbuffer", "centroid", "class", "column_major",
        "compile", "compile_fragment", "CompileShader", "const", "continue", "ComputeShader", "ConsumeStructuredBuffer", "default",
        "DepthStencilState", "DepthStencilView", "discard", "do", "double", "DomainShader", "dword", "else", "export", "extern", "false",
        "for", "fxgroup", "GeometryShader", "groupshared", "half", "Hullshader", "if", "in", "inline", "inout", "InputPatch", "interface",
        "line", "lineadj", "linear", "LineStream", "matrix", "min16float", "min10float", "min16int", "min12int", "min16uint", "namespace",
        "nointerpolation", "noperspective", "NULL", "out", "OutputPatch", "packoffset", "pass", "pixelfragment", "PixelShader", "point",
        "PointStream", "precise", "RasterizerState", "RenderTargetView", "return", "register", "row_major", "RWBuffer",
        "RWByteAddressBuffer", "RWStructuredBuffer", "RWTexture1D", "RWTexture2D", "RWTexture3D", "sample", "sampler", "SamplerState",
        "SamplerComparisonState", "shared", "snorm", "stateblock", "stateblock_state", "static", "string", "struct", "switch",
        "StructuredBuffer", "tbuffer", "technique", "technique10", "technique11", "texture", "Texture1D", "Texture2D", "Texture3D",
        "TextureCube", "Texture2DArray", "Texture2DMS", "triangle", "triangleadj", "TriangleStream", "uniform", "unorm", "unsigned",
        "vector", "vertexfragment", "VertexShader", "void", "volatile", "while", "main", "mul", "lerp", "frac", "rsqrt", "mad",
        "saturate", "asfloat", "asint", "asuint", "fmod", "atan2", "ddx", "ddy", "firstbitlow", "firstbithigh", "countbits",
        "reversebits", "f32tof16", "f16tof32", "stage_input", "stage_output", "skcc_input", "skcc_output",
    };
    for (int i = 0; i < SKCC_COUNTOF(words); i++) {
        if (str_eq_cstr(s, words[i])) {
            return true;
        }
    }
    // vector and matrix type names: float4, int2x3, ...
    static const char* bases[] = { "bool", "int", "uint", "float", "double", "half", "dword" };
    for (int b = 0; b < SKCC_COUNTOF(bases); b++) {
        int n = (int)strlen(bases[b]);
        if ((s.len > n) && (memcmp(s.ptr, bases[b], (size_t)n) == 0)) {
            const char* r = s.ptr + n;
            int rl = s.len - n;
            bool vec = (rl == 1) && (r[0] >= '1') && (r[0] <= '4');
            bool mat = (rl == 3) && (r[0] >= '1') && (r[0] <= '4') && (r[1] == 'x') && (r[2] >= '1') && (r[2] <= '4');
            if (vec || mat) {
                return true;
            }
        }
    }
    return false;
}

// --- module level ---

typedef struct {
    int builtin;
    const char* semantic;
    bool to_int;        // the semantic is uint, the SPIR-V variable int
} sv_t;

static const sv_t* system_value(int b) {
    static const sv_t svs[] = {
        { SPV_BUILTIN_POSITION, "SV_Position", false }, { SPV_BUILTIN_FRAG_COORD, "SV_Position", false },
        { SPV_BUILTIN_VERTEX_INDEX, "SV_VertexID", true }, { SPV_BUILTIN_INSTANCE_INDEX, "SV_InstanceID", true },
        { SPV_BUILTIN_FRONT_FACING, "SV_IsFrontFace", false }, { SPV_BUILTIN_FRAG_DEPTH, "SV_Depth", false },
        { SPV_BUILTIN_SAMPLE_ID, "SV_SampleIndex", true }, { SPV_BUILTIN_PRIMITIVE_ID, "SV_PrimitiveID", true },
        { SPV_BUILTIN_GLOBAL_INVOCATION_ID, "SV_DispatchThreadID", false }, { SPV_BUILTIN_LOCAL_INVOCATION_ID, "SV_GroupThreadID", false },
        { SPV_BUILTIN_WORKGROUP_ID, "SV_GroupID", false }, { SPV_BUILTIN_LOCAL_INVOCATION_INDEX, "SV_GroupIndex", false },
    };
    for (int i = 0; i < SKCC_COUNTOF(svs); i++) {
        if (svs[i].builtin == b) {
            return &svs[i];
        }
    }
    return 0;
}

static void interp_quals(hl_t* c, strbuf_t* sb, uint32_t id) {
    tg_t* g = &c->g;
    if (tg_deco(g, id, SPV_DECO_FLAT, 0)) {
        sb_puts(sb, "nointerpolation ");
    }
    if (tg_deco(g, id, SPV_DECO_NO_PERSPECTIVE, 0)) {
        sb_puts(sb, "noperspective ");
    }
    if (tg_deco(g, id, SPV_DECO_CENTROID, 0)) {
        sb_puts(sb, "centroid ");
    }
    if (tg_deco(g, id, SPV_DECO_SAMPLE, 0)) {
        sb_puts(sb, "sample ");
    }
}

// the stage input or output struct, members ordered by location, built-ins last
static bool io_struct(hl_t* c, bool in) {
    tg_t* g = &c->g;
    int num = 0;
    const char* var = in ? "stage_input" : "stage_output";
    strbuf_t body;
    sb_init(&body, g->a);
    for (int pass = 0; pass < 2; pass++) {
        for (int loc = 0; loc < ((pass == 0) ? REFL_MAX_ATTRS : 1); loc++) {
            for (int k = 0; k < g->num_iface; k++) {
                const spv_inst_t* v = def(c, g->iface[k]);
                if ((v->ops[0] == SPV_SC_INPUT) != in) {
                    continue;
                }
                int b = tg_builtin(g, v->id);
                uint32_t l = 0;
                tg_deco(g, v->id, SPV_DECO_LOCATION, &l);
                if (((pass == 0) && ((b >= 0) || ((int)l != loc))) || ((pass == 1) && (b < 0))) {
                    continue;
                }
                uint32_t type = tg_pointee(g, v->type)->id;
                strbuf_t sb;
                sb_init(&sb, g->a);
                if (b >= 0) {
                    if (b == SPV_BUILTIN_POINT_SIZE) {
                        tg_fix_name(g, v->id, STR("INVALID"));
                        continue;
                    }
                    const sv_t* sv = system_value(b);
                    str_t bn = tg_opname(g, v->id);
                    if (b == SPV_BUILTIN_SAMPLE_MASK) {
                        // int[1] in GLSL: a local array, copied in the prologue or before return
                        tg_fix_name(g, v->id, bn);
                        *(in ? &c->mask_in : &c->mask_out) = bn;
                        sb_printf(&body, "    uint %.*s : SV_Coverage;\n", STR_ARG(bn));
                        num++;
                        continue;
                    }
                    if (!sv) {
                        need(c, str_fmt(g->a, "built-in variable %.*s", STR_ARG(bn)).ptr, false);
                        continue;
                    }
                    if (b == SPV_BUILTIN_SAMPLE_ID) {
                        need(c, "gl_SampleID", c->sm5);
                    }
                    str_t member = str_from_cstr((b == SPV_BUILTIN_POSITION) ? "gl_Position" : (b == SPV_BUILTIN_FRAG_COORD) ? "gl_FragCoord" : bn.ptr);
                    str_t ref = str_fmt(g->a, "%s.%.*s", var, STR_ARG(member));
                    tg_fix_name(g, v->id, sv->to_int ? str_fmt(g->a, "int(%.*s)", STR_ARG(ref)) : ref);
                    sb_printf(&sb, "%s%.*s : %s;", sv->to_int ? "uint " : "", STR_ARG(sv->to_int ? member : decl(g, type, member)), sv->semantic);
                    if (b == SPV_BUILTIN_POSITION) {
                        c->pos_var = v->id;
                    } else if (b == SPV_BUILTIN_FRAG_COORD) {
                        c->coord_var = v->id;
                    }
                } else {
                    if (def(c, type)->op == SPV_OP_TYPE_STRUCT) {
                        need(c, "interface blocks", false);
                        continue;
                    }
                    str_t member = tg_unique(g, tg_opname(g, v->id), v->id);
                    tg_fix_name(g, v->id, str_fmt(g->a, "%s.%.*s", var, STR_ARG(member)));
                    bool target = !in && (c->stage == STAGE_FS);
                    if (!target) {
                        interp_quals(c, &sb, v->id);
                    }
                    sb_printf(&sb, "%.*s : %s%u;", STR_ARG(decl(g, type, member)), target ? "SV_Target" : "TEXCOORD", l);
                }
                sb_printf(&body, "    %.*s\n", STR_ARG(sb_str(&sb)));
                num++;
            }
        }
    }
    if (num > 0) {
        tg_line(g, "struct skcc_%s", in ? "input" : "output");
        tg_line(g, "{");
        sb_put(g->out, sb_str(&body));
        tg_line(g, "};");
        tg_line(g, "");
    }
    return num > 0;
}

static str_t texture_type(hl_t* c, const refl_texture_t* t) {
    const char* comp = (t->sample_type == SAMPLE_TYPE_SINT) ? "int4" : (t->sample_type == SAMPLE_TYPE_UINT) ? "uint4" : "float4";
    const char* type = "Texture2D";
    switch (t->type) {
        case REFL_IMAGE_CUBE: type = "TextureCube"; break;
        case REFL_IMAGE_3D: type = "Texture3D"; break;
        case REFL_IMAGE_ARRAY: type = "Texture2DArray"; break;
        default: type = t->multisampled ? "Texture2DMS" : "Texture2D"; break;
    }
    return str_fmt(c->g.a, "%s<%s>", type, comp);
}

static void global_decls(hl_t* c) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    // structs, except blocks
    for (const spv_inst_t* t = g->m->sections[SPV_SEC_GLOBALS].first; t; t = t->next) {
        if ((t->op != SPV_OP_TYPE_STRUCT) || tg_deco(g, t->id, SPV_DECO_BLOCK, 0) || tg_deco(g, t->id, SPV_DECO_BUFFER_BLOCK, 0)) {
            continue;
        }
        tg_line(g, "struct %.*s", STR_ARG(tg_name(g, t->id)));
        tg_line(g, "{");
        for (int k = 0; k < t->num_ops; k++) {
            tg_line(g, "    %.*s;", STR_ARG(decl(g, t->ops[k], tg_member_name(g, t->id, k))));
        }
        tg_line(g, "};");
        tg_line(g, "");
    }
    // constant arrays and structs
    bool any = false;
    for (const spv_inst_t* k = g->m->sections[SPV_SEC_GLOBALS].first; k; k = k->next) {
        if (tg_is_const_op(k->op) && is_aggregate(c, k->type)) {
            tg_line(g, "static const %.*s = %.*s;", STR_ARG(decl(g, k->type, tg_name(g, k->id))), STR_ARG(init_list(c, k->id)));
            any = true;
        }
    }
    if (any) {
        tg_line(g, "");
    }
    // uniform blocks: flat cbuffer members
    for (int k = 0; k < b->ubs.len; k++) {
        const refl_ub_t* ub = &b->ubs.items[k];
        const spv_inst_t* st = tg_pointee(g, def(c, ub->var)->type);
        tg_line(g, "cbuffer %.*s : register(b%d)", STR_ARG(ub->name), ub->hlsl_b);
        tg_line(g, "{");
        for (int m = 0; m < st->num_ops; m++) {
            uint32_t off = 0;
            tg_member_deco(g, st->id, m, SPV_DECO_OFFSET, &off);
            if (tg_member_deco(g, st->id, m, SPV_DECO_ROW_MAJOR, 0)) {
                need(c, "row_major matrices in uniform blocks", false);
            }
            bool mat = tg_strip_arrays(g, st->ops[m])->op == SPV_OP_TYPE_MATRIX;
            static const char* comps[] = { "", ".y", ".z", ".w" };
            str_t mn = ub_member(c, ub, m);
            arr_push(g->a, &g->used_names, mn);
            tg_line(g, "    %s%.*s : packoffset(c%u%s);", mat ? "row_major " : "", STR_ARG(decl(g, st->ops[m], mn)), off / 16, comps[(off % 16) / 4]);
        }
        tg_line(g, "};");
        tg_line(g, "");
    }
    // resources
    any = false;
    for (int k = 0; k < b->sbufs.len; k++) {
        const refl_sbuf_t* sb = &b->sbufs.items[k];
        need(c, "storage buffers", c->sm5);
        if (sb->readonly) {
            tg_line(g, "ByteAddressBuffer %.*s : register(t%d);", STR_ARG(sb->inst_name), sb->hlsl_t);
        } else {
            tg_line(g, "RWByteAddressBuffer %.*s : register(u%d);", STR_ARG(sb->inst_name), sb->hlsl_u);
        }
        any = true;
    }
    for (int k = 0; k < b->simgs.len; k++) {
        const refl_simg_t* si = &b->simgs.items[k];
        need(c, "storage images", c->sm5);
        const spv_inst_t* it = tg_pointee(g, def(c, si->var)->type);
        int n = format_comps(si->format);
        const char* s = scalar_name(c, it->ops[0]);
        str_t ct = (n == 1) ? str_from_cstr(s) : str_fmt(g->a, "%s%d", s, n);
        const char* dim = (si->type == REFL_IMAGE_3D) ? "Texture3D" : (si->type == REFL_IMAGE_ARRAY) ? "Texture2DArray" : "Texture2D";
        tg_line(g, "RW%s<%.*s> %.*s : register(u%d);", dim, STR_ARG(ct), STR_ARG(si->name), si->hlsl_u);
        any = true;
    }
    for (int k = 0; k < b->textures.len; k++) {
        const refl_texture_t* t = &b->textures.items[k];
        tg_line(g, "%.*s %.*s : register(t%d);", STR_ARG(texture_type(c, t)), STR_ARG(t->name), t->hlsl_t);
        any = true;
    }
    for (int k = 0; k < b->samplers.len; k++) {
        const refl_sampler_t* s = &b->samplers.items[k];
        const char* type = (s->type == SAMPLER_TYPE_COMPARISON) ? "SamplerComparisonState" : "SamplerState";
        tg_line(g, "%s %.*s : register(s%d);", type, STR_ARG(s->name), s->hlsl_s);
        any = true;
    }
    if (any) {
        tg_line(g, "");
    }
    // private and shared variables
    any = false;
    for (const spv_inst_t* v = g->m->sections[SPV_SEC_GLOBALS].first; v; v = v->next) {
        if ((v->op != SPV_OP_VARIABLE) || !g->used[v->id] || ((v->ops[0] != SPV_SC_PRIVATE) && (v->ops[0] != SPV_SC_WORKGROUP))) {
            continue;
        }
        str_t d = decl(g, tg_pointee(g, v->type)->id, tg_name(g, v->id));
        const char* q = (v->ops[0] == SPV_SC_WORKGROUP) ? "groupshared " : "static ";
        if (v->num_ops > 1) {
            tg_line(g, "%s%.*s = %.*s;", q, STR_ARG(d), STR_ARG(init_list(c, v->ops[1])));
        } else {
            tg_line(g, "%s%.*s;", q, STR_ARG(d));
        }
        any = true;
    }
    if (any) {
        tg_line(g, "");
    }
}

// names that the reflection depends on
static void fix_names(hl_t* c) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    static const char* fixed[] = { "stage_input", "stage_output", "skcc_input", "skcc_output", "_w", "_h", "_d", "_n", "_e" };
    for (int k = 0; k < SKCC_COUNTOF(fixed); k++) {
        arr_push(g->a, &g->used_names, str_from_cstr(fixed[k]));
    }
    for (int k = 0; k < b->ubs.len; k++) {
        tg_fix_name(g, b->ubs.items[k].var, b->ubs.items[k].inst_name);
    }
    for (int k = 0; k < b->sbufs.len; k++) {
        tg_fix_name(g, b->sbufs.items[k].var, b->sbufs.items[k].inst_name);
    }
    for (int k = 0; k < b->simgs.len; k++) {
        tg_fix_name(g, b->simgs.items[k].var, b->simgs.items[k].name);
    }
    for (int k = 0; k < b->textures.len; k++) {
        tg_fix_name(g, b->textures.items[k].var, b->textures.items[k].name);
    }
    for (int k = 0; k < b->samplers.len; k++) {
        tg_fix_name(g, b->samplers.items[k].var, b->samplers.items[k].name);
    }
}

bool hlsl_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, uint32_t opts) {
    hl_t c;
    memset(&c, 0, sizeof(c));
    c.refl = refl;
    c.slang = slang;
    c.opts = opts;
    c.stage = refl->stage;
    c.sm5 = (slang == SLANG_HLSL5);
    strbuf_t sb;
    sb_init(&sb, a);
    tg_hooks_t hooks = { expr, constant, stmt, decl, kind, before_return, reserved, 0, prologue };
    tg_init(&c.g, a, d, loc, m, &sb, &hooks, &c);
    tg_t* g = &c.g;
    g->target = slang_name(slang);
    if (!tg_module_info(g)) {
        return false;
    }
    if (!m->first_func || m->first_func->next) {
        tg_error(g, "internal error: HLSL output needs one function (run the optimizer)");
        return false;
    }
    if (c.stage == STAGE_CS) {
        need(&c, "compute shaders", c.sm5);
    }
    fix_names(&c);
    // the IO structs go to a separate buffer: they name the interface variables
    strbuf_t io;
    sb_init(&io, a);
    g->out = &io;
    c.has_in = io_struct(&c, true);
    c.has_out = io_struct(&c, false);
    g->out = &sb;
    tg_assign_names(g);
    global_decls(&c);
    sb_put(&sb, sb_str(&io));
    if (c.has_out) {
        g->entry_ret = STR("stage_output");
    }
    if (c.stage == STAGE_CS) {
        tg_line(g, "[numthreads(%d, %d, %d)]", refl->wg_size[0], refl->wg_size[1], refl->wg_size[2]);
    }
    for (const spv_inst_t* em = m->sections[SPV_SEC_EXECUTION_MODE].first; em; em = em->next) {
        if (em->ops[1] == SPV_MODE_EARLY_FRAGMENT_TESTS) {
            tg_line(g, "[earlydepthstencil]");
        }
    }
    tg_line(g, "%s main(%s)", c.has_out ? "skcc_output" : "void", c.has_in ? "skcc_input stage_input" : "");
    tg_function_body(g, m->first_func, true);
    *out = sb_str(&sb);
    return g->ok;
}
