// LLM maintained
#include "back/msl.h"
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
    bool has_in, has_out;
    uint32_t pos_var;           // gl_Position output, 0: none
    str_t mask_in, mask_out;    // gl_SampleMaskIn, gl_SampleMask: local arrays
    uint64_t* packed;           // by struct id: one bit per packed vector member
    strbuf_t params;            // entry point parameters
    const char* reported[16];   // features with an error already
    int num_reported;
} ms_t;

#define CTX(g) ((ms_t*)(g)->user)

// error once per feature when ok is false
static bool need(ms_t* c, const char* feature, bool ok) {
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

static const spv_inst_t* def(ms_t* c, uint32_t id) {
    return tg_def(&c->g, id);
}

static str_t arg(ms_t* c, uint32_t id) {
    return tg_value(&c->g, id).s;
}

// the parameter list, with a separator when not empty
static strbuf_t* param(ms_t* c) {
    if (c->params.len > 0) {
        sb_puts(&c->params, ", ");
    }
    return &c->params;
}

// --- types ---

static const char* scalar_name(ms_t* c, uint32_t type) {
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

static str_t base_name(ms_t* c, uint32_t type) {
    const spv_inst_t* t = tg_strip_arrays(&c->g, type);
    switch (t ? t->op : 0) {
        case SPV_OP_TYPE_VOID: return STR("void");
        case SPV_OP_TYPE_BOOL:
        case SPV_OP_TYPE_INT:
        case SPV_OP_TYPE_FLOAT: return str_from_cstr(scalar_name(c, t->id));
        case SPV_OP_TYPE_VECTOR: return str_fmt(c->g.a, "%s%u", scalar_name(c, t->id), t->ops[1]);
        case SPV_OP_TYPE_MATRIX:
            // columns x rows, column-major as GLSL
            return str_fmt(c->g.a, "%s%ux%d", scalar_name(c, t->id), t->ops[1], tg_vec_size(&c->g, t->ops[0]));
        case SPV_OP_TYPE_STRUCT: return tg_name(&c->g, t->id);
        default:
            tg_error(&c->g, "internal error: type %s in MSL output", t ? spv_op_name(t->op) : "?");
            return STR("INVALID");
    }
}

static str_t array_suffix(ms_t* c, uint32_t type) {
    str_t s = STR("");
    const spv_inst_t* t = def(c, type);
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        uint32_t n = 1;
        if (t->op == SPV_OP_TYPE_ARRAY) {
            tg_const_u32(&c->g, t->ops[1], &n);
        }
        s = str_fmt(c->g.a, "%.*s[%u]", STR_ARG(s), n);
        t = def(c, t->ops[0]);
    }
    return s;
}

static str_t type_name(tg_t* g, uint32_t type) {
    return base_name(CTX(g), type);
}

static str_t decl(tg_t* g, uint32_t type, str_t name) {
    ms_t* c = CTX(g);
    return str_fmt(g->a, "%.*s %.*s%.*s", STR_ARG(base_name(c, type)), STR_ARG(name), STR_ARG(array_suffix(c, type)));
}

static bool is_aggregate(ms_t* c, uint32_t type) {
    const spv_inst_t* t = def(c, type);
    return t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_STRUCT));
}

static bool packed(tg_t* g, uint32_t sid, int idx) {
    ms_t* c = CTX(g);
    return (idx < 64) && ((c->packed[sid] >> idx) & 1);
}

// true when the last step of an access path is a packed vector member
static bool path_packed(ms_t* c, uint32_t type, const uint32_t* idx, int n, bool literal) {
    bool p = false;
    for (int k = 0; k < n; k++) {
        const spv_inst_t* t = def(c, type);
        uint32_t v = idx[k];
        if (!literal) {
            tg_const_u32(&c->g, idx[k], &v);
        }
        if (t->op == SPV_OP_TYPE_STRUCT) {
            p = packed(&c->g, t->id, (int)v);
            type = t->ops[v];
        } else {
            p = false;
            type = t->ops[0];
        }
    }
    return p;
}

static bool ptr_packed(ms_t* c, uint32_t ptr) {
    const spv_inst_t* i = def(c, ptr);
    if (!i || (i->op != SPV_OP_ACCESS_CHAIN)) {
        return false;
    }
    uint32_t type = tg_pointee(&c->g, tg_type(&c->g, i->ops[0])->id)->id;
    return path_packed(c, type, &i->ops[1], i->num_ops - 1, false);
}

// --- constants ---

static tg_expr_t scalar_const(ms_t* c, const spv_inst_t* t, const uint32_t* v) {
    tg_t* g = &c->g;
    if (t->op == SPV_OP_TYPE_FLOAT) {
        if (!need(c, "double", t->ops[0] != 64)) {
            return tg_mk(STR("0.0"), TG_PREC_PRIMARY);
        }
        float f;
        memcpy(&f, v, 4);
        if (isnan(f) || isinf(f)) {
            return tg_fmt(g, TG_PREC_POSTFIX, "as_type<float>(0x%08xu)", v[0]);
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
static str_t init_list(ms_t* c, uint32_t id) {
    tg_t* g = &c->g;
    const spv_inst_t* i = def(c, id);
    if (!is_aggregate(c, i->type)) {
        return tg_value(g, id).s;
    }
    if (i->op != SPV_OP_CONSTANT_COMPOSITE) {
        return STR("{}");   // null or undef: zero
    }
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_puts(&sb, "{ ");
    for (int k = 0; k < i->num_ops; k++) {
        sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(init_list(c, i->ops[k])));
    }
    sb_puts(&sb, " }");
    return sb_str(&sb);
}

static tg_expr_t constant(tg_t* g, const spv_inst_t* i) {
    ms_t* c = CTX(g);
    const spv_inst_t* t = def(c, i->type);
    if (is_aggregate(c, i->type)) {
        return tg_mk(tg_name(g, i->id), TG_PREC_PRIMARY);     // program scope constant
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
        default: {
            static const uint32_t zero[2] = { 0, 0 };
            if ((t->op == SPV_OP_TYPE_VECTOR) || (t->op == SPV_OP_TYPE_MATRIX)) {
                tg_expr_t z = scalar_const(c, tg_scalar_type(g, t->id), zero);
                return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(%.*s)", STR_ARG(base_name(c, i->type)), STR_ARG(z.s));
            }
            return scalar_const(c, t, zero);
        }
    }
}

// --- expressions ---

// texture and sampler expressions of a (sampled) image value
static void tex_smp(ms_t* c, uint32_t id, str_t* tex, str_t* smp) {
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

static const spv_inst_t* image_type_of(ms_t* c, uint32_t id) {
    const spv_inst_t* t = tg_type(&c->g, id);
    return (t && (t->op == SPV_OP_TYPE_SAMPLED_IMAGE)) ? def(c, t->ops[0]) : t;
}

// number of coordinate components without the array layer
static int coord_dims(const spv_inst_t* it) {
    return (it->ops[1] == SPV_DIM_1D) ? 1 : ((it->ops[1] == SPV_DIM_3D) || (it->ops[1] == SPV_DIM_CUBE)) ? 3 : 2;
}

static str_t swz(int n) {
    static const char* s[] = { "", "x", "xy", "xyz", "xyzw" };
    return str_from_cstr(s[n]);
}

// the first n components of a vector value
static str_t first_comps(ms_t* c, uint32_t id, int n) {
    const spv_inst_t* i = def(c, id);
    if (tg_vec_size(&c->g, i->type) == n) {
        return arg(c, id);
    }
    if (i->op == SPV_OP_CONSTANT_COMPOSITE) {
        // constant: a shorter constructor
        const char* s = scalar_name(c, i->type);
        return tg_call(&c->g, (n == 1) ? s : str_fmt(c->g.a, "%s%d", s, n).ptr, i->ops, n).s;
    }
    return str_fmt(c->g.a, "%.*s.%.*s", STR_ARG(tg_operand(&c->g, id, TG_PREC_POSTFIX)), STR_ARG(swz(n)));
}

// "uint(x)", or a literal for constants
static str_t as_uint(ms_t* c, uint32_t id) {
    uint32_t v;
    if (tg_const_u32(&c->g, id, &v)) {
        return str_fmt(c->g.a, "%uu", v);
    }
    return str_fmt(c->g.a, "uint(%.*s)", STR_ARG(arg(c, id)));
}

// sample coordinates: "coord" or "coord.xy, uint(round(coord.z))" for arrays;
// proj: divided by the last component, q gets the divisor
static str_t sample_coord(ms_t* c, const spv_inst_t* it, uint32_t id, bool proj, str_t* q) {
    tg_t* g = &c->g;
    int n = coord_dims(it);
    bool arrayed = it->ops[3] != 0;
    if (proj) {
        str_t cs = tg_shared(g, id, TG_PREC_POSTFIX);
        *q = str_fmt(g->a, "%.*s.%s", STR_ARG(cs), tg_comp_name((uint32_t)n));
        return str_fmt(g->a, "%.*s.%.*s / %.*s", STR_ARG(cs), STR_ARG(swz(n)), STR_ARG(*q));
    }
    if (!arrayed) {
        return first_comps(c, id, n);
    }
    str_t cs = tg_shared(g, id, TG_PREC_POSTFIX);
    return str_fmt(g->a, "%.*s.%.*s, uint(round(%.*s.%s))", STR_ARG(cs), STR_ARG(swz(n)), STR_ARG(cs), tg_comp_name((uint32_t)n));
}

// integer texel coordinates: "uint2(c)" or "uint2(c.xy), uint(c.z)" for arrays
static str_t texel_coord(ms_t* c, const spv_inst_t* it, uint32_t id, uint32_t offset) {
    tg_t* g = &c->g;
    int n = coord_dims(it);
    str_t un = (n == 1) ? STR("uint") : str_fmt(g->a, "uint%d", n);
    str_t off = offset ? str_fmt(g->a, " + %.*s", STR_ARG(tg_operand(g, offset, TG_PREC_ADD + 1))) : STR("");
    if (it->ops[3] == 0) {
        return str_fmt(g->a, "%.*s(%.*s%.*s)", STR_ARG(un), STR_ARG(tg_operand(g, id, TG_PREC_ADD)), STR_ARG(off));
    }
    str_t cs = tg_shared(g, id, TG_PREC_POSTFIX);
    return str_fmt(g->a, "%.*s(%.*s.%.*s%.*s), uint(%.*s.%s)", STR_ARG(un), STR_ARG(cs), STR_ARG(swz(n)), STR_ARG(off), STR_ARG(cs),
        tg_comp_name((uint32_t)n));
}

static const char* grad_name(const spv_inst_t* it) {
    return (it->ops[1] == SPV_DIM_3D) ? "gradient3d" : (it->ops[1] == SPV_DIM_CUBE) ? "gradientcube" : "gradient2d";
}

static tg_expr_t image_sample(ms_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    bool dref = (i->op == SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) ||
                (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    bool proj = (i->op >= SPV_OP_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    tg_img_ops_t io = tg_image_ops(g, i, dref ? 3 : 2);
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    str_t tex, smp, q = STR("");
    tex_smp(c, i->ops[0], &tex, &smp);
    str_t coord = sample_coord(c, it, i->ops[1], proj, &q);
    strbuf_t sb;
    sb_init(&sb, g->a);
    if (dref) {
        str_t ref = arg(c, i->ops[2]);
        if (proj) {
            ref = str_fmt(g->a, "%.*s / %.*s", STR_ARG(tg_operand(g, i->ops[2], TG_PREC_MUL)), STR_ARG(q));
        }
        sb_printf(&sb, "%.*s.sample_compare(%.*s, %.*s, %.*s", STR_ARG(tex), STR_ARG(smp), STR_ARG(coord), STR_ARG(ref));
    } else {
        sb_printf(&sb, "%.*s.sample(%.*s, %.*s", STR_ARG(tex), STR_ARG(smp), STR_ARG(coord));
    }
    if (io.lod) {
        sb_printf(&sb, ", level(%.*s)", STR_ARG(arg(c, io.lod)));
    } else if (io.dx) {
        sb_printf(&sb, ", %s(%.*s, %.*s)", grad_name(it), STR_ARG(arg(c, io.dx)), STR_ARG(arg(c, io.dy)));
    } else if (io.bias) {
        sb_printf(&sb, ", bias(%.*s)", STR_ARG(arg(c, io.bias)));
    }
    if (io.offset) {
        sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

static tg_expr_t image_query(ms_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    str_t tex, smp;
    tex_smp(c, i->ops[0], &tex, &smp);
    if (i->op == SPV_OP_IMAGE_QUERY_LEVELS) {
        return tg_fmt(g, TG_PREC_POSTFIX, "int(%.*s.get_num_mip_levels())", STR_ARG(tex));
    }
    if (i->op == SPV_OP_IMAGE_QUERY_SAMPLES) {
        return tg_fmt(g, TG_PREC_POSTFIX, "int(%.*s.get_num_samples())", STR_ARG(tex));
    }
    str_t lod = (i->op == SPV_OP_IMAGE_QUERY_SIZE_LOD) ? tg_shared(g, i->ops[1], TG_PREC_LOWEST) : STR("");
    if (lod.len > 0) {
        uint32_t v;
        lod = tg_const_u32(g, i->ops[1], &v) ? str_fmt(g->a, "%uu", v) : str_fmt(g->a, "uint(%.*s)", STR_ARG(lod));
    }
    int n = coord_dims(it);
    if (it->ops[1] == SPV_DIM_CUBE) {
        n = 2;
    }
    static const char* dims[] = { "width", "height", "depth" };
    strbuf_t sb;
    sb_init(&sb, g->a);
    int rn = tg_vec_size(g, i->type);
    sb_printf(&sb, (rn == 1) ? "int(" : "int%d(", rn);
    for (int k = 0; k < n; k++) {
        sb_printf(&sb, "%s%.*s.get_%s(%.*s)", k ? ", " : "", STR_ARG(tex), dims[k], STR_ARG(lod));
    }
    if (it->ops[3] != 0) {
        sb_printf(&sb, ", %.*s.get_array_size()", STR_ARG(tex));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

static tg_expr_t image_op(ms_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    str_t tex, smp;
    switch (i->op) {
        case SPV_OP_IMAGE_FETCH: {
            tg_img_ops_t io = tg_image_ops(g, i, 2);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            tex_smp(c, i->ops[0], &tex, &smp);
            str_t coord = texel_coord(c, it, i->ops[1], io.offset);
            if (io.sample) {
                return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.read(%.*s, %.*s)", STR_ARG(tex), STR_ARG(coord), STR_ARG(as_uint(c, io.sample)));
            }
            str_t lod = io.lod ? as_uint(c, io.lod) : STR("0u");
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.read(%.*s, %.*s)", STR_ARG(tex), STR_ARG(coord), STR_ARG(lod));
        }
        case SPV_OP_IMAGE_READ: {
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s.read(%.*s)", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)), STR_ARG(texel_coord(c, it, i->ops[1], 0)));
        }
        case SPV_OP_IMAGE_GATHER:
        case SPV_OP_IMAGE_DREF_GATHER: {
            tg_img_ops_t io = tg_image_ops(g, i, 3);
            tex_smp(c, i->ops[0], &tex, &smp);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            str_t q;
            str_t coord = sample_coord(c, it, i->ops[1], false, &q);
            bool cube = it->ops[1] == SPV_DIM_CUBE;
            strbuf_t sb;
            sb_init(&sb, g->a);
            if (i->op == SPV_OP_IMAGE_DREF_GATHER) {
                sb_printf(&sb, "%.*s.gather_compare(%.*s, %.*s, %.*s", STR_ARG(tex), STR_ARG(smp), STR_ARG(coord), STR_ARG(arg(c, i->ops[2])));
                if (io.offset) {
                    sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
                }
            } else {
                uint32_t comp = 0;
                tg_const_u32(g, i->ops[2], &comp);
                sb_printf(&sb, "%.*s.gather(%.*s, %.*s", STR_ARG(tex), STR_ARG(smp), STR_ARG(coord));
                if (!cube) {
                    sb_printf(&sb, ", %.*s", STR_ARG(io.offset ? arg(c, io.offset) : STR("int2(0)")));
                }
                sb_printf(&sb, ", component::%s", tg_comp_name(comp & 3));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        case SPV_OP_IMAGE_QUERY_LOD:
            need(c, "textureQueryLod", false);
            return tg_mk(STR("float2(0.0)"), TG_PREC_POSTFIX);
        case SPV_OP_IMAGE_QUERY_SIZE_LOD:
        case SPV_OP_IMAGE_QUERY_SIZE:
        case SPV_OP_IMAGE_QUERY_LEVELS:
        case SPV_OP_IMAGE_QUERY_SAMPLES:
            return image_query(c, i);
        default:
            return image_sample(c, i);
    }
}

typedef struct {
    uint16_t op;
    const char* name;
} ext_func_t;

// "fmt" with each '$' replaced by a
static str_t subst(ms_t* c, const char* fmt, str_t a, str_t t) {
    strbuf_t sb;
    sb_init(&sb, c->g.a);
    for (const char* f = fmt; *f; f++) {
        if (*f == '$') {
            sb_put(&sb, a);
        } else if (*f == '@') {
            sb_put(&sb, t);
        } else {
            sb_putc(&sb, *f);
        }
    }
    return sb_str(&sb);
}

static tg_expr_t ext_inst(ms_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    static const ext_func_t funcs[] = {
        { SPV_GLSL_ROUND, "round" }, { SPV_GLSL_ROUND_EVEN, "rint" }, { SPV_GLSL_TRUNC, "trunc" }, { SPV_GLSL_F_ABS, "abs" },
        { SPV_GLSL_S_ABS, "abs" }, { SPV_GLSL_F_SIGN, "sign" }, { SPV_GLSL_FLOOR, "floor" }, { SPV_GLSL_CEIL, "ceil" },
        { SPV_GLSL_FRACT, "fract" }, { SPV_GLSL_SIN, "sin" }, { SPV_GLSL_COS, "cos" }, { SPV_GLSL_TAN, "tan" },
        { SPV_GLSL_ASIN, "asin" }, { SPV_GLSL_ACOS, "acos" }, { SPV_GLSL_ATAN, "atan" }, { SPV_GLSL_SINH, "sinh" },
        { SPV_GLSL_COSH, "cosh" }, { SPV_GLSL_TANH, "tanh" }, { SPV_GLSL_ASINH, "asinh" }, { SPV_GLSL_ACOSH, "acosh" },
        { SPV_GLSL_ATANH, "atanh" }, { SPV_GLSL_ATAN2, "atan2" }, { SPV_GLSL_POW, "pow" }, { SPV_GLSL_EXP, "exp" },
        { SPV_GLSL_LOG, "log" }, { SPV_GLSL_EXP2, "exp2" }, { SPV_GLSL_LOG2, "log2" }, { SPV_GLSL_SQRT, "sqrt" },
        { SPV_GLSL_INVERSE_SQRT, "rsqrt" }, { SPV_GLSL_DETERMINANT, "determinant" }, { SPV_GLSL_F_MIN, "min" },
        { SPV_GLSL_U_MIN, "min" }, { SPV_GLSL_S_MIN, "min" }, { SPV_GLSL_F_MAX, "max" }, { SPV_GLSL_U_MAX, "max" },
        { SPV_GLSL_S_MAX, "max" }, { SPV_GLSL_F_CLAMP, "clamp" }, { SPV_GLSL_U_CLAMP, "clamp" }, { SPV_GLSL_S_CLAMP, "clamp" },
        { SPV_GLSL_F_MIX, "mix" }, { SPV_GLSL_STEP, "step" }, { SPV_GLSL_SMOOTH_STEP, "smoothstep" }, { SPV_GLSL_FMA, "fma" },
        { SPV_GLSL_LDEXP, "ldexp" }, { SPV_GLSL_LENGTH, "length" }, { SPV_GLSL_DISTANCE, "distance" }, { SPV_GLSL_CROSS, "cross" },
        { SPV_GLSL_NORMALIZE, "normalize" }, { SPV_GLSL_FACE_FORWARD, "faceforward" }, { SPV_GLSL_REFLECT, "reflect" },
        { SPV_GLSL_REFRACT, "refract" }, { SPV_GLSL_PACK_UNORM_4X8, "pack_float_to_unorm4x8" },
        { SPV_GLSL_PACK_SNORM_4X8, "pack_float_to_snorm4x8" }, { SPV_GLSL_PACK_UNORM_2X16, "pack_float_to_unorm2x16" },
        { SPV_GLSL_PACK_SNORM_2X16, "pack_float_to_snorm2x16" }, { SPV_GLSL_UNPACK_UNORM_4X8, "unpack_unorm4x8_to_float" },
        { SPV_GLSL_UNPACK_SNORM_4X8, "unpack_snorm4x8_to_float" }, { SPV_GLSL_UNPACK_UNORM_2X16, "unpack_unorm2x16_to_float" },
        { SPV_GLSL_UNPACK_SNORM_2X16, "unpack_snorm2x16_to_float" },
    };
    uint32_t op = i->ops[1];
    for (int k = 0; k < SKCC_COUNTOF(funcs); k++) {
        if (funcs[k].op == op) {
            return tg_call(g, funcs[k].name, &i->ops[2], i->num_ops - 2);
        }
    }
    // no MSL function: '$' is the argument, '@' the result type
    static const struct {
        uint16_t op;
        const char* fmt;
        int prec;
    } forms[] = {
        { SPV_GLSL_RADIANS, "$ * 0.01745329238", TG_PREC_MUL },
        { SPV_GLSL_DEGREES, "$ * 57.2957802", TG_PREC_MUL },
        { SPV_GLSL_S_SIGN, "@($ > 0) - @($ < 0)", TG_PREC_ADD },
        { SPV_GLSL_FIND_I_LSB, "select(@(ctz($)), @(-1), $ == 0)", TG_PREC_POSTFIX },
        { SPV_GLSL_FIND_U_MSB, "select(@(31) - @(clz($)), @(-1), $ == 0)", TG_PREC_POSTFIX },
        { SPV_GLSL_FIND_S_MSB, "select(@(31) - @(clz(select($, ~$, $ < 0))), @(-1), select($, ~$, $ < 0) == 0)", TG_PREC_POSTFIX },
        { SPV_GLSL_PACK_HALF_2X16, "as_type<uint>(half2($))", TG_PREC_POSTFIX },
        { SPV_GLSL_UNPACK_HALF_2X16, "float2(as_type<half2>($))", TG_PREC_POSTFIX },
    };
    for (int k = 0; k < SKCC_COUNTOF(forms); k++) {
        if (forms[k].op == op) {
            bool once = (op == SPV_GLSL_RADIANS) || (op == SPV_GLSL_DEGREES) || (op == SPV_GLSL_PACK_HALF_2X16) || (op == SPV_GLSL_UNPACK_HALF_2X16);
            str_t a = once ? tg_operand(g, i->ops[2], (forms[k].prec == TG_PREC_MUL) ? TG_PREC_MUL : TG_PREC_LOWEST)
                           : tg_shared(g, i->ops[2], TG_PREC_REL + 1);
            return tg_mk(subst(c, forms[k].fmt, a, base_name(c, i->type)), forms[k].prec);
        }
    }
    const char* name = "this GLSL.std.450 function";
    switch (op) {
        case SPV_GLSL_MATRIX_INVERSE: name = "inverse"; break;
        case SPV_GLSL_INTERPOLATE_AT_CENTROID:
        case SPV_GLSL_INTERPOLATE_AT_SAMPLE:
        case SPV_GLSL_INTERPOLATE_AT_OFFSET: name = "interpolateAt functions"; break;
        default: break;
    }
    need(c, name, false);
    return tg_mk(STR("0"), TG_PREC_PRIMARY);
}

static const char* atomic_name(uint16_t op) {
    switch (op) {
        case SPV_OP_ATOMIC_EXCHANGE: return "exchange";
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE: return "compare_exchange";
        case SPV_OP_ATOMIC_I_ADD: return "fetch_add";
        case SPV_OP_ATOMIC_S_MIN:
        case SPV_OP_ATOMIC_U_MIN: return "fetch_min";
        case SPV_OP_ATOMIC_S_MAX:
        case SPV_OP_ATOMIC_U_MAX: return "fetch_max";
        case SPV_OP_ATOMIC_AND: return "fetch_and";
        case SPV_OP_ATOMIC_OR: return "fetch_or";
        case SPV_OP_ATOMIC_XOR: return "fetch_xor";
        default: return 0;
    }
}

static void atomic(ms_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    const spv_inst_t* p = def(c, i->ops[0]);
    if (p->op == SPV_OP_IMAGE_TEXEL_POINTER) {
        need(c, "image atomics", false);
        return;
    }
    const spv_inst_t* root = def(c, tg_root_var(g, i->ops[0]));
    const char* space = (root && (root->ops[0] == SPV_SC_WORKGROUP)) ? "threadgroup" : "device";
    str_t ptr = str_fmt(g->a, "(%s atomic_%s*)&%.*s", space, tg_is_signed(g, i->type) ? "int" : "uint", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
    if (i->op == SPV_OP_ATOMIC_COMPARE_EXCHANGE) {
        // strong compare-exchange from the weak one; the result is the old value
        str_t cmp = tg_shared(g, i->ops[5], TG_PREC_EQ + 1);
        str_t name = tg_custom_decl(g, i, cmp);
        tg_line(g, "while (!atomic_compare_exchange_weak_explicit(%.*s, &%.*s, %.*s, memory_order_relaxed, memory_order_relaxed) && %.*s == %.*s) {}",
            STR_ARG(ptr), STR_ARG(name), STR_ARG(arg(c, i->ops[4])), STR_ARG(name), STR_ARG(cmp));
        return;
    }
    str_t v = str_fmt(g->a, "atomic_%s_explicit(%.*s, %.*s, memory_order_relaxed)", atomic_name(i->op), STR_ARG(ptr), STR_ARG(arg(c, i->ops[3])));
    tg_custom_decl(g, i, v);
}

static tg_expr_t bitcast(ms_t* c, const spv_inst_t* i) {
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "as_type<%.*s>(%.*s)", STR_ARG(base_name(c, i->type)), STR_ARG(arg(c, i->ops[0])));
}

static tg_expr_t shift_right(ms_t* c, const spv_inst_t* i, bool arith) {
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

static tg_expr_t outer_product(ms_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    // column k is a * b[k]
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

static tg_expr_t wrap_packed(ms_t* c, tg_expr_t e, uint32_t type) {
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "%.*s(%.*s)", STR_ARG(base_name(c, type)), STR_ARG(e.s));
}

static tg_expr_t expr(tg_t* g, const spv_inst_t* i) {
    ms_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_LOAD: {
            tg_expr_t e = tg_value(g, i->ops[0]);
            return ptr_packed(c, i->ops[0]) ? wrap_packed(c, e, i->type) : e;
        }
        case SPV_OP_COMPOSITE_EXTRACT: {
            tg_expr_t e;
            tg_common_expr(g, i, &e);
            uint32_t type = def(c, i->ops[0])->type;
            return path_packed(c, type, &i->ops[1], i->num_ops - 1, true) ? wrap_packed(c, e, i->type) : e;
        }
        case SPV_OP_SAMPLED_IMAGE:
        case SPV_OP_IMAGE:
            return tg_value(g, i->ops[0]);
        case SPV_OP_BITCAST:
            return bitcast(c, i);
        case SPV_OP_VECTOR_TIMES_MATRIX:
        case SPV_OP_MATRIX_TIMES_VECTOR:
        case SPV_OP_MATRIX_TIMES_MATRIX:
            return tg_binop(g, i, "*", TG_PREC_MUL);
        case SPV_OP_F_REM:
            return tg_call2(g, "fmod", i->ops[0], i->ops[1]);
        case SPV_OP_F_MOD: {
            // GLSL mod(): a - b * floor(a / b)
            str_t a = tg_shared(g, i->ops[0], TG_PREC_MUL);
            str_t b = tg_shared(g, i->ops[1], TG_PREC_MUL + 1);
            return tg_fmt(g, TG_PREC_ADD, "%.*s - %.*s * floor(%.*s / %.*s)", STR_ARG(a), STR_ARG(b), STR_ARG(a), STR_ARG(b));
        }
        case SPV_OP_OUTER_PRODUCT:
            return outer_product(c, i);
        case SPV_OP_SELECT:
            if (tg_vec_size(g, def(c, i->ops[0])->type) > 1) {
                return tg_call3(g, "select", i->ops[2], i->ops[1], i->ops[0]);
            }
            return tg_fmt(g, TG_PREC_TERNARY, "%.*s ? %.*s : %.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_LOR)),
                STR_ARG(tg_operand(g, i->ops[1], TG_PREC_ASSIGN)), STR_ARG(tg_operand(g, i->ops[2], TG_PREC_TERNARY)));
        case SPV_OP_SHIFT_RIGHT_LOGICAL:
            return shift_right(c, i, false);
        case SPV_OP_SHIFT_RIGHT_ARITHMETIC:
            return shift_right(c, i, true);
        case SPV_OP_BIT_REVERSE:
            return tg_call1(g, "reverse_bits", i->ops[0]);
        case SPV_OP_BIT_COUNT:
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(popcount(%.*s))", STR_ARG(base_name(c, i->type)), STR_ARG(arg(c, i->ops[0])));
        case SPV_OP_BIT_FIELD_INSERT:
            return tg_fmt(g, TG_PREC_POSTFIX, "insert_bits(%.*s, %.*s, %.*s, %.*s)", STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])),
                STR_ARG(as_uint(c, i->ops[2])), STR_ARG(as_uint(c, i->ops[3])));
        case SPV_OP_BIT_FIELD_S_EXTRACT:
        case SPV_OP_BIT_FIELD_U_EXTRACT:
            return tg_fmt(g, TG_PREC_POSTFIX, "extract_bits(%.*s, %.*s, %.*s)", STR_ARG(arg(c, i->ops[0])), STR_ARG(as_uint(c, i->ops[1])),
                STR_ARG(as_uint(c, i->ops[2])));
        case SPV_OP_DPDX:
        case SPV_OP_DPDX_FINE:
        case SPV_OP_DPDX_COARSE:
            return tg_call1(g, "dfdx", i->ops[0]);
        case SPV_OP_DPDY:
        case SPV_OP_DPDY_FINE:
        case SPV_OP_DPDY_COARSE:
            return tg_call1(g, "dfdy", i->ops[0]);
        case SPV_OP_FWIDTH:
        case SPV_OP_FWIDTH_FINE:
        case SPV_OP_FWIDTH_COARSE:
            return tg_call1(g, "fwidth", i->ops[0]);
        case SPV_OP_EXT_INST:
            return ext_inst(c, i);
        case SPV_OP_IMAGE_TEXEL_POINTER:
            return tg_mk(STR("INVALID"), TG_PREC_PRIMARY);
        case SPV_OP_ARRAY_LENGTH:
            need(c, "the length of storage buffer arrays", false);
            return tg_mk(STR("0"), TG_PREC_PRIMARY);
        default:
            break;
    }
    tg_expr_t e;
    if (tg_common_expr(g, i, &e)) {
        return e;
    }
    if ((i->op >= SPV_OP_IMAGE_SAMPLE_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_QUERY_SAMPLES)) {
        return image_op(c, i);
    }
    tg_error(g, "internal error: %s in MSL output", spv_op_name(i->op));
    return tg_mk(STR("0"), TG_PREC_PRIMARY);
}

// --- statements ---

static int kind(tg_t* g, const spv_inst_t* i) {
    ms_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_COMPOSITE_INSERT:
        case SPV_OP_VECTOR_INSERT_DYNAMIC:
        case SPV_OP_I_ADD_CARRY:
        case SPV_OP_I_SUB_BORROW:
        case SPV_OP_U_MUL_EXTENDED:
        case SPV_OP_S_MUL_EXTENDED:
            return TG_CUSTOM;
        case SPV_OP_COMPOSITE_CONSTRUCT:
            return is_aggregate(c, i->type) ? TG_CUSTOM : -1;
        case SPV_OP_EXT_INST:
            return ((i->ops[1] == SPV_GLSL_MODF_STRUCT) || (i->ops[1] == SPV_GLSL_FREXP_STRUCT)) ? TG_CUSTOM : -1;
        default:
            return atomic_name(i->op) ? TG_CUSTOM : -1;
    }
}

static str_t mem_flags(ms_t* c, uint32_t sem_id) {
    uint32_t sem = 0;
    tg_const_u32(&c->g, sem_id, &sem);
    strbuf_t sb;
    sb_init(&sb, c->g.a);
    if (sem & SPV_SEM_WORKGROUP_MEMORY) {
        sb_puts(&sb, "mem_flags::mem_threadgroup");
    }
    if (sem & SPV_SEM_UNIFORM_MEMORY) {
        sb_printf(&sb, "%smem_flags::mem_device", sb.len ? " | " : "");
    }
    if (sem & SPV_SEM_IMAGE_MEMORY) {
        sb_printf(&sb, "%smem_flags::mem_texture", sb.len ? " | " : "");
    }
    return (sb.len > 0) ? sb_str(&sb) : STR("mem_flags::mem_none");
}

static void stmt(tg_t* g, const spv_inst_t* i) {
    ms_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_STORE:
            tg_assign(g, tg_value(g, i->ops[0]).s, def(c, i->ops[1])->type, arg(c, i->ops[1]));
            return;
        case SPV_OP_IMAGE_WRITE: {
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            tg_line(g, "%.*s.write(%.*s, %.*s);", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)), STR_ARG(arg(c, i->ops[2])),
                STR_ARG(texel_coord(c, it, i->ops[1], 0)));
            return;
        }
        case SPV_OP_CONTROL_BARRIER:
            tg_line(g, "threadgroup_barrier(%.*s);", STR_ARG(mem_flags(c, i->ops[2])));
            return;
        case SPV_OP_MEMORY_BARRIER:
            need(c, "memory barriers outside compute shaders", c->stage == STAGE_CS);
            tg_line(g, "threadgroup_barrier(%.*s);", STR_ARG(mem_flags(c, i->ops[1])));
            return;
        case SPV_OP_COMPOSITE_INSERT: {
            str_t name = tg_custom_decl(g, i, arg(c, i->ops[1]));
            uint32_t type = i->type;
            str_t dst = tg_access(g, name, &type, &i->ops[2], i->num_ops - 2, true);
            tg_assign(g, dst, type, arg(c, i->ops[0]));
            return;
        }
        case SPV_OP_VECTOR_INSERT_DYNAMIC: {
            str_t name = tg_custom_decl(g, i, arg(c, i->ops[0]));
            tg_line(g, "%.*s[%.*s] = %.*s;", STR_ARG(name), STR_ARG(arg(c, i->ops[2])), STR_ARG(arg(c, i->ops[1])));
            return;
        }
        case SPV_OP_COMPOSITE_CONSTRUCT: {
            // arrays and structs: one assignment per element
            str_t name = tg_custom_decl(g, i, STR(""));
            const spv_inst_t* t = def(c, i->type);
            for (int k = 0; k < i->num_ops; k++) {
                bool st = t->op == SPV_OP_TYPE_STRUCT;
                str_t e = st ? str_fmt(g->a, "%.*s.%.*s", STR_ARG(name), STR_ARG(tg_member_name(g, t->id, k))) : str_fmt(g->a, "%.*s[%d]", STR_ARG(name), k);
                tg_assign(g, e, st ? t->ops[k] : t->ops[0], arg(c, i->ops[k]));
            }
            return;
        }
        case SPV_OP_EXT_INST: {
            str_t n = tg_custom_decl(g, i, STR(""));
            const char* fn = (i->ops[1] == SPV_GLSL_MODF_STRUCT) ? "modf" : "frexp";
            tg_line(g, "%.*s._m0 = %s(%.*s, %.*s._m1);", STR_ARG(n), fn, STR_ARG(arg(c, i->ops[2])), STR_ARG(n));
            return;
        }
        default:
            if (atomic_name(i->op)) {
                atomic(c, i);
            } else {
                need(c, spv_op_name(i->op), false);
            }
            return;
    }
}

static void before_return(tg_t* g) {
    ms_t* c = CTX(g);
    if (c->mask_out.len > 0) {
        tg_line(g, "out.%.*s = uint(%.*s[0]);", STR_ARG(c->mask_out), STR_ARG(c->mask_out));
    }
    if ((c->stage != STAGE_VS) || !c->pos_var) {
        return;
    }
    if (c->opts & INPUT_OPT_FIXUP_CLIPSPACE) {
        tg_line(g, "out.gl_Position.z = (out.gl_Position.z + out.gl_Position.w) * 0.5;");
    }
    if (c->opts & INPUT_OPT_FLIP_VERT_Y) {
        tg_line(g, "out.gl_Position.y = -out.gl_Position.y;");
    }
}

static void prologue(tg_t* g) {
    ms_t* c = CTX(g);
    if (c->has_out) {
        tg_line(g, "main0_out out = {};");
    }
    // private and shared variables: no program scope variables in MSL
    for (const spv_inst_t* v = g->m->sections[SPV_SEC_GLOBALS].first; v; v = v->next) {
        if ((v->op != SPV_OP_VARIABLE) || !g->used[v->id] || ((v->ops[0] != SPV_SC_PRIVATE) && (v->ops[0] != SPV_SC_WORKGROUP))) {
            continue;
        }
        uint32_t type = tg_pointee(g, v->type)->id;
        if (v->ops[0] == SPV_SC_WORKGROUP) {
            tg_line(g, "threadgroup %.*s;", STR_ARG(decl(g, type, tg_name(g, v->id))));
        } else if (v->num_ops > 1) {
            tg_decl_init(g, type, tg_name(g, v->id), tg_value(g, v->ops[1]).s);
        } else {
            tg_line(g, "%.*s;", STR_ARG(decl(g, type, tg_name(g, v->id))));
        }
    }
    if (c->mask_in.len > 0) {
        tg_line(g, "int %.*s[1] = { int(%.*s_param) };", STR_ARG(c->mask_in), STR_ARG(c->mask_in));
    }
    if (c->mask_out.len > 0) {
        tg_line(g, "int %.*s[1] = { -1 };", STR_ARG(c->mask_out));
    }
}

static bool reserved(str_t s) {
    static const char* words[] = {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break", "case", "catch", "char", "class",
        "compl", "const", "constexpr", "const_cast", "continue", "decltype", "default", "delete", "do", "double", "dynamic_cast",
        "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long",
        "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private", "protected",
        "public", "register", "reinterpret_cast", "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast",
        "struct", "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union",
        "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq", "kernel", "vertex", "fragment",
        "compute", "device", "constant", "threadgroup", "thread", "sampler", "texture", "array", "vec", "matrix", "half", "uint",
        "ushort", "uchar", "size_t", "ptrdiff_t", "metal", "main0", "main0_in", "main0_out", "in", "out", "bias", "level",
        "gradient2d", "gradient3d", "gradientcube", "min_lod_clamp", "component", "access", "coord", "address", "filter",
        "mip_filter", "compare_func", "discard_fragment", "select", "mix", "fract", "rsqrt", "rint", "saturate", "dfdx", "dfdy",
        "fmod", "atan2", "popcount", "ctz", "clz", "extract_bits", "insert_bits", "reverse_bits", "as_type", "fma", "abs",
        "sign", "round", "trunc", "floor", "ceil", "min", "max", "clamp", "step", "smoothstep", "length", "distance", "cross",
        "normalize", "dot", "faceforward", "reflect", "refract", "determinant", "transpose", "any", "all", "isnan", "isinf",
        "pow", "exp", "exp2", "log", "log2", "sqrt", "sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "asinh",
        "acosh", "atanh", "ldexp", "frexp", "modf", "fwidth", "threadgroup_barrier", "mem_flags", "memory_order_relaxed",
        "atomic_int", "atomic_uint", "depth2d", "depth2d_array", "depthcube", "texture2d", "texture3d", "texturecube",
        "texture2d_array", "texture2d_ms", "access", "sample", "write", "read", "read_write",
    };
    for (int i = 0; i < SKCC_COUNTOF(words); i++) {
        if (str_eq_cstr(s, words[i])) {
            return true;
        }
    }
    if ((s.len >= 2) && (s.ptr[0] == '_') && (s.ptr[1] == 'i')) {
        return true;    // array copy loop indices
    }
    // vector and matrix type names: float4, int2x3, packed_float3, ...
    if ((s.len > 7) && (memcmp(s.ptr, "packed_", 7) == 0)) {
        return true;
    }
    static const char* bases[] = { "bool", "char", "uchar", "short", "ushort", "int", "uint", "long", "ulong", "half", "float", "double" };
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

// --- buffer layouts ---

typedef struct {
    int size, align;
} lay_t;

static int align_up(int v, int a) {
    return (v + a - 1) / a * a;
}

static lay_t struct_layout(ms_t* c, uint32_t sid, strbuf_t* sb);

// MSL size and alignment of a type (packed members are handled by the struct)
static lay_t natural(ms_t* c, uint32_t type) {
    const spv_inst_t* t = def(c, type);
    switch (t->op) {
        case SPV_OP_TYPE_BOOL: return (lay_t){ 1, 1 };
        case SPV_OP_TYPE_INT:
        case SPV_OP_TYPE_FLOAT: return (lay_t){ (int)t->ops[0] / 8, (int)t->ops[0] / 8 };
        case SPV_OP_TYPE_VECTOR: {
            lay_t s = natural(c, t->ops[0]);
            int n = (t->ops[1] == 3) ? 4 : (int)t->ops[1];
            return (lay_t){ s.size * n, s.size * n };
        }
        case SPV_OP_TYPE_MATRIX: {
            lay_t col = natural(c, t->ops[0]);
            return (lay_t){ col.size * (int)t->ops[1], col.align };
        }
        case SPV_OP_TYPE_ARRAY:
        case SPV_OP_TYPE_RUNTIME_ARRAY: {
            uint32_t n = 1;
            if (t->op == SPV_OP_TYPE_ARRAY) {
                tg_const_u32(&c->g, t->ops[1], &n);
            }
            lay_t e = natural(c, t->ops[0]);
            return (lay_t){ e.size * (int)n, e.align };
        }
        case SPV_OP_TYPE_STRUCT: return struct_layout(c, type, 0);
        default: return (lay_t){ 4, 4 };
    }
}

// checks the array and matrix strides of a buffer member against the MSL layout
static void check_strides(ms_t* c, uint32_t sid, int m) {
    tg_t* g = &c->g;
    uint32_t type = def(c, sid)->ops[m];
    for (const spv_inst_t* t = def(c, type); t; t = def(c, t->ops[0])) {
        if ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
            uint32_t stride = 0;
            if (tg_deco(g, t->id, SPV_DECO_ARRAY_STRIDE, &stride) && ((int)stride != natural(c, t->ops[0]).size)) {
                need(c, "this array stride in a buffer", false);
            }
            continue;
        }
        if (t->op == SPV_OP_TYPE_MATRIX) {
            uint32_t ms = 0;
            if (tg_member_deco(g, sid, m, SPV_DECO_ROW_MAJOR, 0)) {
                need(c, "row_major matrices", false);
            }
            if (tg_member_deco(g, sid, m, SPV_DECO_MATRIX_STRIDE, &ms) && ((int)ms != natural(c, t->ops[0]).size)) {
                need(c, "this matrix stride in a buffer", false);
            }
        } else if (tg_strip_arrays(g, t->id)->op == SPV_OP_TYPE_BOOL) {
            need(c, "bool in buffers", false);
        }
        break;
    }
}

// size of a struct type; writes the members to sb (when not NULL). Structs with
// Offset decorations (buffer layouts) get packed vectors and padding members.
static lay_t struct_layout(ms_t* c, uint32_t sid, strbuf_t* sb) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, sid);
    bool layout = (t->num_ops > 0) && tg_member_deco(g, sid, 0, SPV_DECO_OFFSET, 0);
    int cur = 0, align = 1;
    for (int m = 0; m < t->num_ops; m++) {
        lay_t l = natural(c, t->ops[m]);
        bool pk = false;
        int start = align_up(cur, l.align);
        if (layout) {
            uint32_t off = 0, next = 0;
            tg_member_deco(g, sid, m, SPV_DECO_OFFSET, &off);
            const spv_inst_t* mt = def(c, t->ops[m]);
            if ((mt->op == SPV_OP_TYPE_VECTOR) && (mt->ops[1] == 3) && (m + 1 < t->num_ops) && tg_member_deco(g, sid, m + 1, SPV_DECO_OFFSET, &next) &&
                (next < off + 16)) {
                pk = true;
                l = (lay_t){ 12, 4 };
                start = align_up(cur, 4);
                if (m < 64) {
                    c->packed[sid] |= (uint64_t)1 << m;
                }
            }
            if (start < (int)off) {
                if (sb) {
                    sb_printf(sb, "    char _pad%d[%d];\n", m, (int)off - start);
                }
                start = (int)off;
            } else if (start > (int)off) {
                need(c, "this buffer layout", false);
            }
            if (sb) {
                check_strides(c, sid, m);
            }
        }
        if (sb) {
            str_t name = tg_member_name(g, sid, m);
            if (pk) {
                sb_printf(sb, "    packed_%s3 %.*s;\n", scalar_name(c, t->ops[m]), STR_ARG(name));
            } else {
                sb_printf(sb, "    %.*s;\n", STR_ARG(decl(g, t->ops[m], name)));
            }
        }
        cur = start + l.size;
        align = (l.align > align) ? l.align : align;
    }
    int size = align_up(cur, align);
    // arrays of this struct with a larger stride: padding at the end
    for (const spv_inst_t* a = g->m->sections[SPV_SEC_GLOBALS].first; layout && a; a = a->next) {
        uint32_t stride = 0;
        if (((a->op == SPV_OP_TYPE_ARRAY) || (a->op == SPV_OP_TYPE_RUNTIME_ARRAY)) && (a->ops[0] == sid) && tg_deco(g, a->id, SPV_DECO_ARRAY_STRIDE, &stride) &&
            ((int)stride > size)) {
            if (sb) {
                sb_printf(sb, "    char _pad%d[%d];\n", t->num_ops, (int)stride - size);
            }
            size = (int)stride;
        }
    }
    return (lay_t){ size, align };
}

// --- module level ---

typedef struct {
    int builtin;
    const char* attr;
    bool to_int;        // the MSL value is uint, the SPIR-V variable int
} bi_t;

static const bi_t* builtin_attr(int b) {
    static const bi_t bis[] = {
        { SPV_BUILTIN_POSITION, "position", false }, { SPV_BUILTIN_FRAG_COORD, "position", false },
        { SPV_BUILTIN_POINT_SIZE, "point_size", false }, { SPV_BUILTIN_FRAG_DEPTH, "depth(any)", false },
        { SPV_BUILTIN_VERTEX_INDEX, "vertex_id", true }, { SPV_BUILTIN_INSTANCE_INDEX, "instance_id", true },
        { SPV_BUILTIN_FRONT_FACING, "front_facing", false }, { SPV_BUILTIN_POINT_COORD, "point_coord", false },
        { SPV_BUILTIN_SAMPLE_ID, "sample_id", true }, { SPV_BUILTIN_GLOBAL_INVOCATION_ID, "thread_position_in_grid", false },
        { SPV_BUILTIN_LOCAL_INVOCATION_ID, "thread_position_in_threadgroup", false },
        { SPV_BUILTIN_WORKGROUP_ID, "threadgroup_position_in_grid", false },
        { SPV_BUILTIN_LOCAL_INVOCATION_INDEX, "thread_index_in_threadgroup", false },
        { SPV_BUILTIN_NUM_WORKGROUPS, "threadgroups_per_grid", false },
    };
    for (int i = 0; i < SKCC_COUNTOF(bis); i++) {
        if (bis[i].builtin == b) {
            return &bis[i];
        }
    }
    return 0;
}

// fragment input interpolation attribute
static const char* interp_attr(ms_t* c, uint32_t id) {
    tg_t* g = &c->g;
    if (tg_deco(g, id, SPV_DECO_FLAT, 0)) {
        return ", flat";
    }
    bool np = tg_deco(g, id, SPV_DECO_NO_PERSPECTIVE, 0);
    if (tg_deco(g, id, SPV_DECO_CENTROID, 0)) {
        return np ? ", centroid_no_perspective" : ", centroid_perspective";
    }
    if (tg_deco(g, id, SPV_DECO_SAMPLE, 0)) {
        return np ? ", sample_no_perspective" : ", sample_perspective";
    }
    return np ? ", center_no_perspective" : "";
}

// the stage input or output struct, members ordered by location, built-ins last;
// built-in inputs become entry point parameters
static bool io_struct(ms_t* c, bool in) {
    tg_t* g = &c->g;
    int num = 0;
    const char* var = in ? "in" : "out";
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
                if (b >= 0) {
                    str_t bn = tg_opname(g, v->id);
                    if (b == SPV_BUILTIN_SAMPLE_MASK) {
                        // int[1] in GLSL: a local array, copied in the prologue or before return
                        tg_fix_name(g, v->id, bn);
                        *(in ? &c->mask_in : &c->mask_out) = bn;
                        if (in) {
                            sb_printf(param(c), "uint %.*s_param [[sample_mask]]", STR_ARG(bn));
                        } else {
                            sb_printf(&body, "    uint %.*s [[sample_mask]];\n", STR_ARG(bn));
                            num++;
                        }
                        continue;
                    }
                    const bi_t* bi = builtin_attr(b);
                    if (!bi) {
                        need(c, str_fmt(g->a, "built-in variable %.*s", STR_ARG(bn)).ptr, false);
                        continue;
                    }
                    str_t member = str_from_cstr((b == SPV_BUILTIN_POSITION) ? "gl_Position" : (b == SPV_BUILTIN_FRAG_COORD) ? "gl_FragCoord" : bn.ptr);
                    str_t d = bi->to_int ? str_fmt(g->a, "uint %.*s", STR_ARG(member)) : decl(g, type, member);
                    if (in) {
                        tg_fix_name(g, v->id, bi->to_int ? str_fmt(g->a, "int(%.*s)", STR_ARG(member)) : member);
                        sb_printf(param(c), "%.*s [[%s]]", STR_ARG(d), bi->attr);
                    } else {
                        tg_fix_name(g, v->id, str_fmt(g->a, "out.%.*s", STR_ARG(member)));
                        sb_printf(&body, "    %.*s [[%s]];\n", STR_ARG(d), bi->attr);
                        num++;
                    }
                    if (b == SPV_BUILTIN_POSITION) {
                        c->pos_var = v->id;
                    }
                    continue;
                }
                if (def(c, type)->op == SPV_OP_TYPE_STRUCT) {
                    need(c, "interface blocks", false);
                    continue;
                }
                str_t member = tg_unique(g, tg_opname(g, v->id), v->id);
                tg_fix_name(g, v->id, str_fmt(g->a, "%s.%.*s", var, STR_ARG(member)));
                const char* attr = "user(locn%u)%s";
                if (in && (c->stage == STAGE_VS)) {
                    attr = "attribute(%u)%s";
                } else if (!in && (c->stage == STAGE_FS)) {
                    attr = "color(%u)%s";
                }
                const char* extra = (in && (c->stage == STAGE_FS)) ? interp_attr(c, v->id) : "";
                uint32_t index = 0;
                if (!in && (c->stage == STAGE_FS) && tg_deco(g, v->id, SPV_DECO_INDEX, &index) && (index == 1)) {
                    extra = ", index(1)";   // dual-source blending
                }
                char a[64];
                snprintf(a, sizeof(a), attr, l, extra);
                sb_printf(&body, "    %.*s [[%s]];\n", STR_ARG(decl(g, type, member)), a);
                num++;
            }
        }
    }
    if (num > 0) {
        tg_line(g, "struct main0_%s", var);
        tg_line(g, "{");
        sb_put(g->out, sb_str(&body));
        tg_line(g, "};");
        tg_line(g, "");
    }
    return num > 0;
}

static str_t texture_type(ms_t* c, const refl_texture_t* t) {
    const char* comp = (t->sample_type == SAMPLE_TYPE_SINT) ? "int" : (t->sample_type == SAMPLE_TYPE_UINT) ? "uint" : "float";
    bool depth = t->sample_type == SAMPLE_TYPE_DEPTH;
    const char* type = depth ? "depth2d" : "texture2d";
    switch (t->type) {
        case REFL_IMAGE_CUBE: type = depth ? "depthcube" : "texturecube"; break;
        case REFL_IMAGE_3D: type = "texture3d"; break;
        case REFL_IMAGE_ARRAY: type = depth ? "depth2d_array" : "texture2d_array"; break;
        default:
            if (t->multisampled) {
                type = depth ? "depth2d_ms" : "texture2d_ms";
            }
            break;
    }
    return str_fmt(c->g.a, "%s<%s>", type, comp);
}

static void global_decls(ms_t* c) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    // structs (all, blocks are the buffer types)
    for (const spv_inst_t* t = g->m->sections[SPV_SEC_GLOBALS].first; t; t = t->next) {
        if (t->op != SPV_OP_TYPE_STRUCT) {
            continue;
        }
        strbuf_t sb;
        sb_init(&sb, g->a);
        struct_layout(c, t->id, &sb);
        tg_line(g, "struct %.*s", STR_ARG(tg_name(g, t->id)));
        tg_line(g, "{");
        sb_put(g->out, sb_str(&sb));
        tg_line(g, "};");
        tg_line(g, "");
    }
    // constant arrays and structs
    bool any = false;
    for (const spv_inst_t* k = g->m->sections[SPV_SEC_GLOBALS].first; k; k = k->next) {
        if (tg_is_const_op(k->op) && is_aggregate(c, k->type)) {
            tg_line(g, "constant %.*s = %.*s;", STR_ARG(decl(g, k->type, tg_name(g, k->id))), STR_ARG(init_list(c, k->id)));
            any = true;
        }
    }
    if (any) {
        tg_line(g, "");
    }
    // resources: entry point parameters
    for (int k = 0; k < b->ubs.len; k++) {
        const refl_ub_t* ub = &b->ubs.items[k];
        const spv_inst_t* st = tg_pointee(g, def(c, ub->var)->type);
        sb_printf(param(c), "constant %.*s& %.*s [[buffer(%d)]]", STR_ARG(tg_name(g, st->id)), STR_ARG(ub->inst_name), ub->msl_buffer);
    }
    for (int k = 0; k < b->sbufs.len; k++) {
        const refl_sbuf_t* sb = &b->sbufs.items[k];
        const spv_inst_t* st = tg_pointee(g, def(c, sb->var)->type);
        sb_printf(param(c), "%sdevice %.*s& %.*s [[buffer(%d)]]", sb->readonly ? "const " : "", STR_ARG(tg_name(g, st->id)), STR_ARG(sb->inst_name), sb->msl_buffer);
    }
    for (int k = 0; k < b->textures.len; k++) {
        const refl_texture_t* t = &b->textures.items[k];
        sb_printf(param(c), "%.*s %.*s [[texture(%d)]]", STR_ARG(texture_type(c, t)), STR_ARG(t->name), t->msl_texture);
    }
    for (int k = 0; k < b->simgs.len; k++) {
        const refl_simg_t* si = &b->simgs.items[k];
        const spv_inst_t* it = tg_pointee(g, def(c, si->var)->type);
        const char* dim = (si->type == REFL_IMAGE_3D) ? "texture3d" : (si->type == REFL_IMAGE_ARRAY) ? "texture2d_array" : "texture2d";
        const char* acc = si->writeonly ? "write" : tg_deco(g, si->var, SPV_DECO_NON_WRITABLE, 0) ? "read" : "read_write";
        sb_printf(param(c), "%s<%s, access::%s> %.*s [[texture(%d)]]", dim, scalar_name(c, it->ops[0]), acc, STR_ARG(si->name), si->msl_texture);
    }
    for (int k = 0; k < b->samplers.len; k++) {
        const refl_sampler_t* s = &b->samplers.items[k];
        sb_printf(param(c), "sampler %.*s [[sampler(%d)]]", STR_ARG(s->name), s->msl_sampler);
    }
}

// names that the reflection depends on
static void fix_names(ms_t* c) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    static const char* fixed[] = { "in", "out", "main0", "main0_in", "main0_out" };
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

bool msl_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, uint32_t opts) {
    ms_t c;
    memset(&c, 0, sizeof(c));
    c.refl = refl;
    c.slang = slang;
    c.opts = opts;
    c.stage = refl->stage;
    strbuf_t sb;
    sb_init(&sb, a);
    sb_init(&c.params, a);
    tg_hooks_t hooks = { expr, constant, stmt, decl, kind, before_return, reserved, 0, prologue, type_name, packed };
    tg_init(&c.g, a, d, loc, m, &sb, &hooks, &c);
    tg_t* g = &c.g;
    g->target = slang_name(slang);
    g->discard = "discard_fragment();";
    g->array_copy = true;
    c.packed = arena_alloc(a, sizeof(uint64_t) * (g->bound + 1));
    memset(c.packed, 0, sizeof(uint64_t) * (g->bound + 1));
    if (!tg_module_info(g)) {
        return false;
    }
    if (!m->first_func || m->first_func->next) {
        tg_error(g, "internal error: MSL output needs one function (run the optimizer)");
        return false;
    }
    fix_names(&c);
    // the IO structs go to a separate buffer: they name the interface variables
    strbuf_t io;
    sb_init(&io, a);
    g->out = &io;
    c.has_out = io_struct(&c, false);
    c.has_in = io_struct(&c, true);
    str_t builtins = sb_str(&c.params);     // built-in inputs go after the resources
    sb_init(&c.params, a);
    g->out = &sb;
    tg_assign_names(g);
    tg_line(g, "#include <metal_stdlib>");
    tg_line(g, "#include <simd/simd.h>");
    tg_line(g, "");
    tg_line(g, "using namespace metal;");
    tg_line(g, "");
    if (c.has_in) {
        sb_puts(param(&c), "main0_in in [[stage_in]]");
    }
    global_decls(&c);
    if (builtins.len > 0) {
        sb_put(param(&c), builtins);
    }
    sb_put(&sb, sb_str(&io));
    if (c.has_out) {
        g->entry_ret = STR("out");
    }
    const char* attr = "";
    for (const spv_inst_t* em = m->sections[SPV_SEC_EXECUTION_MODE].first; em; em = em->next) {
        if (em->ops[1] == SPV_MODE_EARLY_FRAGMENT_TESTS) {
            attr = "[[early_fragment_tests]] ";
        }
    }
    const char* kw = (c.stage == STAGE_VS) ? "vertex" : (c.stage == STAGE_FS) ? "fragment" : "kernel";
    tg_line(g, "%s%s %s main0(%.*s)", attr, kw, c.has_out ? "main0_out" : "void", STR_ARG(sb_str(&c.params)));
    tg_function_body(g, m->first_func, true);
    *out = sb_str(&sb);
    return g->ok;
}
