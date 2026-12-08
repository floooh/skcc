// LLM maintained
#include "back/glsl.h"
#include "back/textgen.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    tg_t g;
    const refl_stage_t* refl;
    slang_t slang;
    bool es;
    int version;
    uint32_t opts;
    stage_t stage;
    uint32_t pos_var;           // gl_Position output, 0: none
    uint32_t entry;             // entry point function id
    uint32_t* iface;            // entry point interface ids
    int num_iface;
    bool sample_vars;           // ES: GL_OES_sample_variables
    bool image_atomics;         // ES: GL_OES_shader_image_atomic
    const char* reported[16];   // features with an error already
    int num_reported;
} gl_t;

#define CTX(g) ((gl_t*)(g)->user)

// error when a feature needs a newer GLSL version (es 0: not in GLSL ES)
static bool need(gl_t* c, const char* feature, int core, int es) {
    bool ok = c->es ? ((es > 0) && (c->version >= es)) : (c->version >= core);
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

// --- types ---

static const spv_inst_t* def(gl_t* c, uint32_t id) {
    return tg_def(&c->g, id);
}

static const char* dim_name(uint32_t dim) {
    switch (dim) {
        case SPV_DIM_1D: return "1D";
        case SPV_DIM_2D: return "2D";
        case SPV_DIM_3D: return "3D";
        case SPV_DIM_CUBE: return "Cube";
        case SPV_DIM_RECT: return "2DRect";
        case SPV_DIM_BUFFER: return "Buffer";
        default: return "INVALID";
    }
}

static const char* scalar_prefix(gl_t* c, uint32_t type) {
    const spv_inst_t* s = tg_scalar_type(&c->g, type);
    if (!s) {
        return "";
    }
    switch (s->op) {
        case SPV_OP_TYPE_BOOL: return "b";
        case SPV_OP_TYPE_INT: return s->ops[1] ? "i" : "u";
        case SPV_OP_TYPE_FLOAT: return (s->ops[0] == 64) ? "d" : "";
        default: return "";
    }
}

// opaque type name; shadow adds "Shadow" to sampler names
static str_t opaque_name(gl_t* c, const spv_inst_t* img, bool sampler, bool shadow) {
    const char* prefix = scalar_prefix(c, img->ops[0]);
    uint32_t dim = img->ops[1];
    bool arrayed = img->ops[3] != 0;
    bool ms = img->ops[4] != 0;
    if (dim == SPV_DIM_1D) {
        need(c, "1D textures", 110, 0);
    }
    if ((dim == SPV_DIM_CUBE) && arrayed) {
        need(c, "cube array textures", 400, 0);
    }
    if (ms) {
        need(c, "multisampled textures", 150, 310);
    }
    return str_fmt(c->g.a, "%s%s%s%s%s%s", prefix, sampler ? "sampler" : "image", dim_name(dim), ms ? "MS" : "", arrayed ? "Array" : "",
        shadow ? "Shadow" : "");
}

static str_t base_name(gl_t* c, uint32_t type) {
    const spv_inst_t* t = def(c, type);
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        t = def(c, t->ops[0]);
    }
    if (!t) {
        return STR("INVALID");
    }
    switch (t->op) {
        case SPV_OP_TYPE_VOID: return STR("void");
        case SPV_OP_TYPE_BOOL: return STR("bool");
        case SPV_OP_TYPE_INT:
            if (t->ops[0] == 64) {
                tg_error(&c->g, "64-bit integers are not supported by %s", slang_name(c->slang));
            }
            return t->ops[1] ? STR("int") : STR("uint");
        case SPV_OP_TYPE_FLOAT:
            if (t->ops[0] == 64) {
                need(c, "double", 400, 0);
                return STR("double");
            }
            return STR("float");
        case SPV_OP_TYPE_VECTOR:
            if (tg_scalar_type(&c->g, t->ops[0])->op != SPV_OP_TYPE_BOOL) {
                base_name(c, t->ops[0]);    // errors for 64-bit types
            }
            return str_fmt(c->g.a, "%svec%u", scalar_prefix(c, t->ops[0]), t->ops[1]);
        case SPV_OP_TYPE_MATRIX: {
            uint32_t rows = (uint32_t)tg_vec_size(&c->g, t->ops[0]);
            const char* p = scalar_prefix(c, t->ops[0]);
            if (rows == t->ops[1]) {
                return str_fmt(c->g.a, "%smat%u", p, rows);
            }
            return str_fmt(c->g.a, "%smat%ux%u", p, t->ops[1], rows);
        }
        case SPV_OP_TYPE_STRUCT:
            return tg_name(&c->g, t->id);
        case SPV_OP_TYPE_IMAGE:
            return opaque_name(c, t, false, false);
        case SPV_OP_TYPE_SAMPLED_IMAGE:
            return opaque_name(c, def(c, t->ops[0]), true, false);
        default:
            tg_error(&c->g, "internal error: type %s in GLSL output", spv_op_name(t->op));
            return STR("INVALID");
    }
}

static str_t array_suffix(gl_t* c, uint32_t type) {
    str_t s = STR("");
    const spv_inst_t* t = def(c, type);
    int dims = 0;
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        if (++dims == 2) {
            need(c, "arrays of arrays", 430, 310);
        }
        uint32_t n = 0;
        if (t->op == SPV_OP_TYPE_ARRAY) {
            tg_const_u32(&c->g, t->ops[1], &n);
            s = str_fmt(c->g.a, "%.*s[%u]", STR_ARG(s), n);
        } else {
            s = str_fmt(c->g.a, "%.*s[]", STR_ARG(s));
        }
        t = def(c, t->ops[0]);
    }
    return s;
}

// type name for constructors: "vec3", "float[4]"
static str_t ctor_name(gl_t* c, uint32_t type) {
    return str_fmt(c->g.a, "%.*s%.*s", STR_ARG(base_name(c, type)), STR_ARG(array_suffix(c, type)));
}

// ES: "highp " for numbers in fragment shaders and for all opaque types
static const char* precision(gl_t* c, uint32_t type) {
    if (!c->es) {
        return "";
    }
    if (tg_is_opaque(&c->g, type)) {
        return "highp ";
    }
    if (c->stage != STAGE_FS) {
        return "";
    }
    const spv_inst_t* t = def(c, type);
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        t = def(c, t->ops[0]);
    }
    const spv_inst_t* s = t ? tg_scalar_type(&c->g, t->id) : 0;
    return (s && ((s->op == SPV_OP_TYPE_FLOAT) || (s->op == SPV_OP_TYPE_INT))) ? "highp " : "";
}

static str_t decl(tg_t* g, uint32_t type, str_t name) {
    gl_t* c = CTX(g);
    return str_fmt(g->a, "%s%.*s %.*s%.*s", precision(c, type), STR_ARG(base_name(c, type)), STR_ARG(name), STR_ARG(array_suffix(c, type)));
}

// --- constants ---

static tg_expr_t scalar_const(gl_t* c, const spv_inst_t* t, const uint32_t* v) {
    tg_t* g = &c->g;
    if (t->op == SPV_OP_TYPE_FLOAT) {
        if (t->ops[0] == 64) {
            double d;
            uint64_t bits = (uint64_t)v[0] | ((uint64_t)v[1] << 32);
            memcpy(&d, &bits, 8);
            tg_expr_t e = tg_fmt(g, TG_PREC_PRIMARY, "%.17gLF", d);
            if (!strchr(e.s.ptr, '.') && !strchr(e.s.ptr, 'e')) {
                e = tg_fmt(g, TG_PREC_PRIMARY, "%.17g.0LF", d);
            }
            e.prec = (d < 0) ? TG_PREC_UNARY : TG_PREC_PRIMARY;
            return e;
        }
        float f;
        memcpy(&f, v, 4);
        str_t s = tg_float_literal(g, f);
        return tg_mk(s, ((s.ptr[0] == '-') || (s.ptr[0] == '(')) ? TG_PREC_UNARY : TG_PREC_PRIMARY);
    }
    if (t->op == SPV_OP_TYPE_INT) {
        if (t->ops[0] == 64) {
            base_name(c, t->id);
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
    if (t->op == SPV_OP_TYPE_BOOL) {
        return tg_mk(v[0] ? STR("true") : STR("false"), TG_PREC_PRIMARY);
    }
    return tg_mk(STR("INVALID"), TG_PREC_PRIMARY);
}

static tg_expr_t null_value(gl_t* c, uint32_t type) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, type);
    static const uint32_t zero[2] = { 0, 0 };
    switch (t->op) {
        case SPV_OP_TYPE_BOOL:
        case SPV_OP_TYPE_INT:
        case SPV_OP_TYPE_FLOAT:
            return scalar_const(c, t, zero);
        case SPV_OP_TYPE_VECTOR:
        case SPV_OP_TYPE_MATRIX: {
            tg_expr_t z = scalar_const(c, tg_scalar_type(g, type), zero);
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(%.*s)", STR_ARG(base_name(c, type)), STR_ARG(z.s));
        }
        case SPV_OP_TYPE_STRUCT:
        case SPV_OP_TYPE_ARRAY: {
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_put(&sb, ctor_name(c, type));
            sb_putc(&sb, '(');
            uint32_t n = (uint32_t)t->num_ops;
            if (t->op == SPV_OP_TYPE_ARRAY) {
                tg_const_u32(g, t->ops[1], &n);
            }
            for (uint32_t k = 0; k < n; k++) {
                tg_expr_t e = null_value(c, (t->op == SPV_OP_TYPE_ARRAY) ? t->ops[0] : t->ops[k]);
                sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(e.s));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        default:
            tg_error(g, "internal error: null value of %s", spv_op_name(t->op));
            return tg_mk(STR("0"), TG_PREC_PRIMARY);
    }
}

static tg_expr_t constant(tg_t* g, const spv_inst_t* i) {
    gl_t* c = CTX(g);
    uint32_t bi;
    if (tg_deco(g, i->id, SPV_DECO_BUILT_IN, &bi) && (bi == SPV_BUILTIN_WORKGROUP_SIZE)) {
        return tg_mk(STR("gl_WorkGroupSize"), TG_PREC_PRIMARY);
    }
    const spv_inst_t* t = def(c, i->type);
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
        case SPV_OP_SPEC_CONSTANT_COMPOSITE: {
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_put(&sb, ctor_name(c, i->type));
            sb_putc(&sb, '(');
            for (int k = 0; k < i->num_ops; k++) {
                tg_expr_t e = tg_value(g, i->ops[k]);
                sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(e.s));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        default:
            return null_value(c, i->type);
    }
}

// --- access paths ---

static const char* comp_name(uint32_t k) {
    static const char* names[] = { "x", "y", "z", "w" };
    return (k < 4) ? names[k] : "INVALID";
}

// index expression, unsigned values as int
static str_t index_expr(gl_t* c, uint32_t id, int prec) {
    if (!tg_is_signed(&c->g, def(c, id)->type)) {
        uint32_t k;
        if (tg_const_u32(&c->g, id, &k)) {
            return str_fmt(c->g.a, "%u", k);
        }
        tg_expr_t e = tg_value(&c->g, id);
        return str_fmt(c->g.a, "int(%.*s)", STR_ARG(e.s));
    }
    return tg_operand(&c->g, id, prec);
}

// base followed by indices; type: type id of the base value, updated to the result type
static str_t access(gl_t* c, str_t base, uint32_t* type, const uint32_t* idx, int n, bool literal) {
    tg_t* g = &c->g;
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_put(&sb, base);
    for (int k = 0; k < n; k++) {
        const spv_inst_t* t = def(c, *type);
        uint32_t v = idx[k];
        bool is_const = literal || tg_const_u32(g, idx[k], &v);
        switch (t->op) {
            case SPV_OP_TYPE_STRUCT:
                sb_printf(&sb, ".%.*s", STR_ARG(tg_member_name(g, t->id, (int)v)));
                *type = t->ops[v];
                break;
            case SPV_OP_TYPE_VECTOR:
                if (is_const) {
                    sb_printf(&sb, ".%s", comp_name(v));
                } else {
                    sb_printf(&sb, "[%.*s]", STR_ARG(index_expr(c, idx[k], TG_PREC_LOWEST)));
                }
                *type = t->ops[0];
                break;
            default:
                if (is_const) {
                    sb_printf(&sb, "[%u]", v);
                } else {
                    sb_printf(&sb, "[%.*s]", STR_ARG(index_expr(c, idx[k], TG_PREC_LOWEST)));
                }
                *type = t->ops[0];
                break;
        }
    }
    return sb_str(&sb);
}

static uint32_t root_var(gl_t* c, uint32_t id) {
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
            case SPV_OP_IMAGE_TEXEL_POINTER:
                id = i->ops[0];
                break;
            case SPV_OP_VARIABLE:
                return id;
            default:
                return 0;
        }
    }
    return 0;
}

// --- flattened uniform blocks ---

static const refl_ub_t* flat_ub(gl_t* c, uint32_t ptr) {
    const refl_ub_t* ub = refl_find_ub(&c->refl->bindings, root_var(c, ptr));
    return (ub && ub->flattened) ? ub : 0;
}

typedef struct {
    int off;            // constant byte offset
    str_t dyn;          // dynamic vec4 offset, "" when none
    str_t comp_dyn;     // dynamic vector component, "" when none
} flat_pos_t;

// "<name>[<row>]" for vec4 row k (k in addition to the position)
static str_t flat_row(gl_t* c, str_t name, const flat_pos_t* p, int k) {
    int row = (p->off / 16) + k;
    if (p->dyn.len == 0) {
        return str_fmt(c->g.a, "%.*s[%d]", STR_ARG(name), row);
    }
    if (row == 0) {
        return str_fmt(c->g.a, "%.*s[%.*s]", STR_ARG(name), STR_ARG(p->dyn));
    }
    return str_fmt(c->g.a, "%.*s[%d + %.*s]", STR_ARG(name), row, STR_ARG(p->dyn));
}

static str_t flat_value(gl_t* c, str_t name, flat_pos_t p, uint32_t type) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, type);
    int comp = (p.off % 16) / 4;
    switch (t->op) {
        case SPV_OP_TYPE_FLOAT:
        case SPV_OP_TYPE_INT:
            if (p.comp_dyn.len > 0) {
                if (comp == 0) {
                    return str_fmt(g->a, "%.*s[%.*s]", STR_ARG(flat_row(c, name, &p, 0)), STR_ARG(p.comp_dyn));
                }
                return str_fmt(g->a, "%.*s[%d + %.*s]", STR_ARG(flat_row(c, name, &p, 0)), comp, STR_ARG(p.comp_dyn));
            }
            return str_fmt(g->a, "%.*s.%s", STR_ARG(flat_row(c, name, &p, 0)), comp_name((uint32_t)comp));
        case SPV_OP_TYPE_VECTOR: {
            int n = (int)t->ops[1];
            if ((n == 4) && (comp == 0)) {
                return flat_row(c, name, &p, 0);
            }
            char sw[5] = { 0 };
            for (int k = 0; k < n; k++) {
                sw[k] = "xyzw"[(comp + k) & 3];
            }
            return str_fmt(g->a, "%.*s.%s", STR_ARG(flat_row(c, name, &p, 0)), sw);
        }
        case SPV_OP_TYPE_MATRIX: {
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_put(&sb, base_name(c, type));
            sb_putc(&sb, '(');
            for (uint32_t k = 0; k < t->ops[1]; k++) {
                flat_pos_t cp = p;
                cp.off += (int)k * 16;
                sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(flat_value(c, name, cp, t->ops[0])));
            }
            sb_putc(&sb, ')');
            return sb_str(&sb);
        }
        case SPV_OP_TYPE_ARRAY: {
            uint32_t n = 0, stride = 16;
            tg_const_u32(g, t->ops[1], &n);
            tg_deco(g, type, SPV_DECO_ARRAY_STRIDE, &stride);
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_put(&sb, ctor_name(c, type));
            sb_putc(&sb, '(');
            for (uint32_t k = 0; k < n; k++) {
                flat_pos_t cp = p;
                cp.off += (int)(k * stride);
                sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(flat_value(c, name, cp, t->ops[0])));
            }
            sb_putc(&sb, ')');
            return sb_str(&sb);
        }
        default:
            tg_error(g, "internal error: %s in a flattened uniform block", spv_op_name(t->op));
            return STR("0");
    }
}

typedef ARR(uint32_t) u32_arr_t;

static void flat_indices(gl_t* c, uint32_t ptr, u32_arr_t* out) {
    const spv_inst_t* i = def(c, ptr);
    if (i->op == SPV_OP_ACCESS_CHAIN) {
        flat_indices(c, i->ops[0], out);
        for (int k = 1; k < i->num_ops; k++) {
            arr_push(c->g.a, out, i->ops[k]);
        }
    }
}

static tg_expr_t flat_load(gl_t* c, const refl_ub_t* ub, uint32_t ptr) {
    tg_t* g = &c->g;
    u32_arr_t idx = { 0 };
    flat_indices(c, ptr, &idx);
    uint32_t type = tg_pointee(g, def(c, ub->var)->type)->id;
    flat_pos_t p = { 0, STR(""), STR("") };
    for (int k = 0; k < idx.len; k++) {
        const spv_inst_t* t = def(c, type);
        uint32_t v = 0;
        bool is_const = tg_const_u32(g, idx.items[k], &v);
        uint32_t stride = 16;
        switch (t->op) {
            case SPV_OP_TYPE_STRUCT: {
                uint32_t off = 0;
                tg_member_deco(g, type, (int)v, SPV_DECO_OFFSET, &off);
                if (tg_member_deco(g, type, (int)v, SPV_DECO_ROW_MAJOR, 0)) {
                    tg_error(g, "row_major matrices in uniform blocks are not supported by %s", slang_name(c->slang));
                }
                p.off += (int)off;
                type = t->ops[v];
                continue;
            }
            case SPV_OP_TYPE_VECTOR:
                if (is_const) {
                    p.off += (int)v * 4;
                } else {
                    p.comp_dyn = index_expr(c, idx.items[k], TG_PREC_ADD);
                }
                type = t->ops[0];
                continue;
            case SPV_OP_TYPE_ARRAY:
                tg_deco(g, type, SPV_DECO_ARRAY_STRIDE, &stride);
                break;
            default:
                break;  // matrix column: stride 16 in std140
        }
        if (is_const) {
            p.off += (int)(v * stride);
        } else {
            str_t term = index_expr(c, idx.items[k], TG_PREC_MUL);
            if (stride != 16) {
                term = str_fmt(g->a, "%.*s * %u", STR_ARG(term), stride / 16);
            }
            p.dyn = (p.dyn.len == 0) ? term : str_fmt(g->a, "%.*s + %.*s", STR_ARG(p.dyn), STR_ARG(term));
        }
        type = t->ops[0];
    }
    return tg_mk(flat_value(c, ub->name, p, type), TG_PREC_POSTFIX);
}

// --- expressions ---

static str_t arg(gl_t* c, uint32_t id) {
    return tg_value(&c->g, id).s;
}

static tg_expr_t call1(gl_t* c, const char* fn, uint32_t a) {
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "%s(%.*s)", fn, STR_ARG(arg(c, a)));
}

static tg_expr_t call2(gl_t* c, const char* fn, uint32_t a, uint32_t b) {
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "%s(%.*s, %.*s)", fn, STR_ARG(arg(c, a)), STR_ARG(arg(c, b)));
}

static tg_expr_t call3(gl_t* c, const char* fn, uint32_t a, uint32_t b, uint32_t d) {
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "%s(%.*s, %.*s, %.*s)", fn, STR_ARG(arg(c, a)), STR_ARG(arg(c, b)), STR_ARG(arg(c, d)));
}

static tg_expr_t binop(gl_t* c, const spv_inst_t* i, const char* op, int prec) {
    str_t a = tg_operand(&c->g, i->ops[0], prec);
    str_t b = tg_operand(&c->g, i->ops[1], prec + 1);
    return tg_fmt(&c->g, prec, "%.*s %s %.*s", STR_ARG(a), op, STR_ARG(b));
}

static bool is_vector(gl_t* c, uint32_t id) {
    const spv_inst_t* t = tg_type(&c->g, id);
    return t && (t->op == SPV_OP_TYPE_VECTOR);
}

// comparison: operator for scalars, function for vectors
static tg_expr_t compare(gl_t* c, const spv_inst_t* i, const char* op, const char* fn) {
    if (is_vector(c, i->ops[0])) {
        return call2(c, fn, i->ops[0], i->ops[1]);
    }
    return binop(c, i, op, (op[0] == '=' || op[0] == '!') ? TG_PREC_EQ : TG_PREC_REL);
}

static str_t sampled_name(gl_t* c, uint32_t si) {
    const spv_inst_t* i = def(c, si);
    if (i->op == SPV_OP_SAMPLED_IMAGE) {
        uint32_t tv = root_var(c, i->ops[0]);
        uint32_t sv = root_var(c, i->ops[1]);
        const refl_pair_t* p = refl_find_pair(&c->refl->bindings, tv, sv);
        if (!p) {
            tg_error(&c->g, "internal error: no texture-sampler pair for '%.*s' and '%.*s'", STR_ARG(tg_opname(&c->g, tv)),
                STR_ARG(tg_opname(&c->g, sv)));
            return STR("INVALID");
        }
        return p->name;
    }
    if (i->op == SPV_OP_IMAGE) {
        return sampled_name(c, i->ops[0]);
    }
    if ((i->op == SPV_OP_LOAD) || (i->op == SPV_OP_COPY_OBJECT)) {
        const spv_inst_t* v = def(c, root_var(c, si));
        if (v && (v->op == SPV_OP_VARIABLE) && (def(c, tg_pointee(&c->g, v->type)->id)->op == SPV_OP_TYPE_SAMPLED_IMAGE)) {
            tg_error(&c->g, "combined image samplers are not supported");
            return STR("INVALID");
        }
        return tg_value(&c->g, i->ops[0]).s;
    }
    tg_error(&c->g, "functions with texture or sampler parameters are not supported yet");
    return STR("INVALID");
}

// image type of a sampled image or image value
static const spv_inst_t* image_type_of(gl_t* c, uint32_t id) {
    const spv_inst_t* t = tg_type(&c->g, id);
    if (t && (t->op == SPV_OP_TYPE_SAMPLED_IMAGE)) {
        t = def(c, t->ops[0]);
    }
    return t;
}

typedef struct {
    uint32_t bias, lod, dx, dy, offset, sample;
    bool const_offset;
} img_ops_t;

static img_ops_t image_operands(gl_t* c, const spv_inst_t* i, int first) {
    img_ops_t io;
    memset(&io, 0, sizeof(io));
    if (first >= i->num_ops) {
        return io;
    }
    uint32_t mask = i->ops[first];
    int k = first + 1;
    if (mask & SPV_IMAGE_OP_BIAS) {
        io.bias = i->ops[k++];
    }
    if (mask & SPV_IMAGE_OP_LOD) {
        io.lod = i->ops[k++];
    }
    if (mask & SPV_IMAGE_OP_GRAD) {
        io.dx = i->ops[k++];
        io.dy = i->ops[k++];
    }
    if (mask & SPV_IMAGE_OP_CONST_OFFSET) {
        io.offset = i->ops[k++];
        io.const_offset = true;
    }
    if (mask & SPV_IMAGE_OP_OFFSET) {
        io.offset = i->ops[k++];
    }
    if (mask & SPV_IMAGE_OP_CONST_OFFSETS) {
        tg_error(&c->g, "textureGatherOffsets is not supported by %s", slang_name(c->slang));
        k++;
    }
    if (mask & SPV_IMAGE_OP_SAMPLE) {
        io.sample = i->ops[k++];
    }
    return io;
}

// coordinate with the depth reference value: vecN(coord, dref), for proj
// vecN(coord, dref, q); only the components the image needs (SPIR-V allows more)
static str_t dref_coord(gl_t* c, const spv_inst_t* it, uint32_t coord, uint32_t dref, bool proj) {
    tg_t* g = &c->g;
    int n = (it->ops[1] == SPV_DIM_1D) ? 1 : ((it->ops[1] == SPV_DIM_3D) || (it->ops[1] == SPV_DIM_CUBE)) ? 3 : 2;
    n += (it->ops[3] != 0) ? 1 : 0;
    int size = tg_vec_size(g, def(c, coord)->type);
    str_t cs = tg_operand(g, coord, TG_PREC_POSTFIX);
    char sw[5] = { 0 };
    for (int k = 0; k < n; k++) {
        sw[k] = "xyzw"[k];
    }
    str_t used = (size == n) ? arg(c, coord) : str_fmt(g->a, "%.*s.%s", STR_ARG(cs), sw);
    if (proj) {
        return str_fmt(g->a, "vec%d(%.*s, %.*s, %.*s.%c)", n + 2, STR_ARG(used), STR_ARG(arg(c, dref)), STR_ARG(cs), "xyzw"[n & 3]);
    }
    return str_fmt(g->a, "vec%d(%.*s, %.*s)", n + 1, STR_ARG(used), STR_ARG(arg(c, dref)));
}

static tg_expr_t image_sample(gl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    bool dref = (i->op == SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) ||
                (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    bool proj = (i->op >= SPV_OP_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    img_ops_t io = image_operands(c, i, dref ? 3 : 2);
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    bool cube_array_shadow = dref && (it->ops[1] == SPV_DIM_CUBE) && (it->ops[3] != 0);
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_puts(&sb, proj ? "textureProj" : "texture");
    if (io.lod) {
        sb_puts(&sb, "Lod");
    } else if (io.dx) {
        sb_puts(&sb, "Grad");
    }
    if (io.offset) {
        sb_puts(&sb, "Offset");
    }
    sb_printf(&sb, "(%.*s, ", STR_ARG(sampled_name(c, i->ops[0])));
    if (dref && !cube_array_shadow) {
        sb_put(&sb, dref_coord(c, it, i->ops[1], i->ops[2], proj));
    } else {
        sb_put(&sb, arg(c, i->ops[1]));
        if (dref) {
            sb_printf(&sb, ", %.*s", STR_ARG(arg(c, i->ops[2])));
        }
    }
    if (io.lod) {
        sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.lod)));
    } else if (io.dx) {
        sb_printf(&sb, ", %.*s, %.*s", STR_ARG(arg(c, io.dx)), STR_ARG(arg(c, io.dy)));
    }
    if (io.offset) {
        sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
    }
    if (io.bias) {
        sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.bias)));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

static tg_expr_t image_op(gl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    switch (i->op) {
        case SPV_OP_IMAGE_FETCH: {
            img_ops_t io = image_operands(c, i, 2);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            str_t img = sampled_name(c, i->ops[0]);
            str_t lod = io.sample ? arg(c, io.sample) : io.lod ? arg(c, io.lod) : STR("0");
            if (io.offset) {
                return tg_fmt(g, TG_PREC_POSTFIX, "texelFetchOffset(%.*s, %.*s, %.*s, %.*s)", STR_ARG(img), STR_ARG(arg(c, i->ops[1])), STR_ARG(lod),
                    STR_ARG(arg(c, io.offset)));
            }
            if (it->ops[1] == SPV_DIM_BUFFER) {
                return tg_fmt(g, TG_PREC_POSTFIX, "texelFetch(%.*s, %.*s)", STR_ARG(img), STR_ARG(arg(c, i->ops[1])));
            }
            return tg_fmt(g, TG_PREC_POSTFIX, "texelFetch(%.*s, %.*s, %.*s)", STR_ARG(img), STR_ARG(arg(c, i->ops[1])), STR_ARG(lod));
        }
        case SPV_OP_IMAGE_GATHER:
        case SPV_OP_IMAGE_DREF_GATHER: {
            need(c, "textureGather", 400, 310);
            img_ops_t io = image_operands(c, i, 3);
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_printf(&sb, "textureGather%s(%.*s, %.*s", io.offset ? "Offset" : "", STR_ARG(sampled_name(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])));
            uint32_t comp = 1;
            bool zero = (i->op == SPV_OP_IMAGE_GATHER) && tg_const_u32(g, i->ops[2], &comp) && (comp == 0);
            if (io.offset) {
                if (i->op == SPV_OP_IMAGE_DREF_GATHER) {
                    sb_printf(&sb, ", %.*s", STR_ARG(arg(c, i->ops[2])));
                }
                sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
                if ((i->op == SPV_OP_IMAGE_GATHER) && !zero) {
                    sb_printf(&sb, ", %.*s", STR_ARG(arg(c, i->ops[2])));
                }
            } else if (!zero) {
                sb_printf(&sb, ", %.*s", STR_ARG(arg(c, i->ops[2])));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        case SPV_OP_IMAGE_READ: {
            img_ops_t io = image_operands(c, i, 2);
            if (io.sample) {
                return call3(c, "imageLoad", i->ops[0], i->ops[1], io.sample);
            }
            return call2(c, "imageLoad", i->ops[0], i->ops[1]);
        }
        case SPV_OP_IMAGE_QUERY_SIZE_LOD:
            return tg_fmt(g, TG_PREC_POSTFIX, "textureSize(%.*s, %.*s)", STR_ARG(sampled_name(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])));
        case SPV_OP_IMAGE_QUERY_SIZE: {
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            if (it->ops[5] == 2) {
                return call1(c, "imageSize", i->ops[0]);
            }
            return tg_fmt(g, TG_PREC_POSTFIX, "textureSize(%.*s)", STR_ARG(sampled_name(c, i->ops[0])));
        }
        case SPV_OP_IMAGE_QUERY_LOD:
            need(c, "textureQueryLod", 400, 0);
            return tg_fmt(g, TG_PREC_POSTFIX, "textureQueryLod(%.*s, %.*s)", STR_ARG(sampled_name(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])));
        case SPV_OP_IMAGE_QUERY_LEVELS:
            need(c, "textureQueryLevels", 430, 0);
            return tg_fmt(g, TG_PREC_POSTFIX, "textureQueryLevels(%.*s)", STR_ARG(sampled_name(c, i->ops[0])));
        case SPV_OP_IMAGE_QUERY_SAMPLES: {
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            need(c, "textureSamples", 450, 0);
            if (it->ops[5] == 2) {
                return call1(c, "imageSamples", i->ops[0]);
            }
            return tg_fmt(g, TG_PREC_POSTFIX, "textureSamples(%.*s)", STR_ARG(sampled_name(c, i->ops[0])));
        }
        default:
            return image_sample(c, i);
    }
}

typedef struct {
    uint16_t op;
    const char* name;
    int core, es;       // minimum versions, es 0: not in GLSL ES
} ext_func_t;

static tg_expr_t ext_inst(gl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    static const ext_func_t funcs[] = {
        { SPV_GLSL_ROUND, "round", 130, 300 }, { SPV_GLSL_ROUND_EVEN, "roundEven", 130, 300 }, { SPV_GLSL_TRUNC, "trunc", 130, 300 },
        { SPV_GLSL_F_ABS, "abs", 110, 300 }, { SPV_GLSL_S_ABS, "abs", 130, 300 }, { SPV_GLSL_F_SIGN, "sign", 110, 300 },
        { SPV_GLSL_S_SIGN, "sign", 130, 300 }, { SPV_GLSL_FLOOR, "floor", 110, 300 }, { SPV_GLSL_CEIL, "ceil", 110, 300 },
        { SPV_GLSL_FRACT, "fract", 110, 300 }, { SPV_GLSL_RADIANS, "radians", 110, 300 }, { SPV_GLSL_DEGREES, "degrees", 110, 300 },
        { SPV_GLSL_SIN, "sin", 110, 300 }, { SPV_GLSL_COS, "cos", 110, 300 }, { SPV_GLSL_TAN, "tan", 110, 300 },
        { SPV_GLSL_ASIN, "asin", 110, 300 }, { SPV_GLSL_ACOS, "acos", 110, 300 }, { SPV_GLSL_ATAN, "atan", 110, 300 },
        { SPV_GLSL_SINH, "sinh", 130, 300 }, { SPV_GLSL_COSH, "cosh", 130, 300 }, { SPV_GLSL_TANH, "tanh", 130, 300 },
        { SPV_GLSL_ASINH, "asinh", 130, 300 }, { SPV_GLSL_ACOSH, "acosh", 130, 300 }, { SPV_GLSL_ATANH, "atanh", 130, 300 },
        { SPV_GLSL_ATAN2, "atan", 110, 300 }, { SPV_GLSL_POW, "pow", 110, 300 }, { SPV_GLSL_EXP, "exp", 110, 300 },
        { SPV_GLSL_LOG, "log", 110, 300 }, { SPV_GLSL_EXP2, "exp2", 110, 300 }, { SPV_GLSL_LOG2, "log2", 110, 300 },
        { SPV_GLSL_SQRT, "sqrt", 110, 300 }, { SPV_GLSL_INVERSE_SQRT, "inversesqrt", 110, 300 },
        { SPV_GLSL_DETERMINANT, "determinant", 150, 300 }, { SPV_GLSL_MATRIX_INVERSE, "inverse", 140, 300 },
        { SPV_GLSL_F_MIN, "min", 110, 300 }, { SPV_GLSL_U_MIN, "min", 130, 300 }, { SPV_GLSL_S_MIN, "min", 130, 300 },
        { SPV_GLSL_F_MAX, "max", 110, 300 }, { SPV_GLSL_U_MAX, "max", 130, 300 }, { SPV_GLSL_S_MAX, "max", 130, 300 },
        { SPV_GLSL_F_CLAMP, "clamp", 110, 300 }, { SPV_GLSL_U_CLAMP, "clamp", 130, 300 }, { SPV_GLSL_S_CLAMP, "clamp", 130, 300 },
        { SPV_GLSL_F_MIX, "mix", 110, 300 }, { SPV_GLSL_STEP, "step", 110, 300 }, { SPV_GLSL_SMOOTH_STEP, "smoothstep", 110, 300 },
        { SPV_GLSL_LDEXP, "ldexp", 400, 310 }, { SPV_GLSL_PACK_SNORM_4X8, "packSnorm4x8", 400, 310 },
        { SPV_GLSL_PACK_UNORM_4X8, "packUnorm4x8", 400, 310 }, { SPV_GLSL_PACK_SNORM_2X16, "packSnorm2x16", 420, 300 },
        { SPV_GLSL_PACK_UNORM_2X16, "packUnorm2x16", 410, 300 }, { SPV_GLSL_PACK_HALF_2X16, "packHalf2x16", 420, 300 },
        { SPV_GLSL_PACK_DOUBLE_2X32, "packDouble2x32", 400, 0 }, { SPV_GLSL_UNPACK_SNORM_2X16, "unpackSnorm2x16", 420, 300 },
        { SPV_GLSL_UNPACK_UNORM_2X16, "unpackUnorm2x16", 410, 300 }, { SPV_GLSL_UNPACK_HALF_2X16, "unpackHalf2x16", 420, 300 },
        { SPV_GLSL_UNPACK_SNORM_4X8, "unpackSnorm4x8", 400, 310 }, { SPV_GLSL_UNPACK_UNORM_4X8, "unpackUnorm4x8", 400, 310 },
        { SPV_GLSL_UNPACK_DOUBLE_2X32, "unpackDouble2x32", 400, 0 }, { SPV_GLSL_LENGTH, "length", 110, 300 },
        { SPV_GLSL_DISTANCE, "distance", 110, 300 }, { SPV_GLSL_CROSS, "cross", 110, 300 }, { SPV_GLSL_NORMALIZE, "normalize", 110, 300 },
        { SPV_GLSL_FACE_FORWARD, "faceforward", 110, 300 }, { SPV_GLSL_REFLECT, "reflect", 110, 300 },
        { SPV_GLSL_REFRACT, "refract", 110, 300 }, { SPV_GLSL_FIND_I_LSB, "findLSB", 400, 310 },
        { SPV_GLSL_FIND_S_MSB, "findMSB", 400, 310 }, { SPV_GLSL_FIND_U_MSB, "findMSB", 400, 310 },
        { SPV_GLSL_INTERPOLATE_AT_CENTROID, "interpolateAtCentroid", 400, 0 },
        { SPV_GLSL_INTERPOLATE_AT_SAMPLE, "interpolateAtSample", 400, 0 },
        { SPV_GLSL_INTERPOLATE_AT_OFFSET, "interpolateAtOffset", 400, 0 },
    };
    uint32_t op = i->ops[1];
    if (op == SPV_GLSL_FMA) {
        // fma() is GLSL 4.00 and ES 3.20
        if (!c->es && (c->version >= 400)) {
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_printf(&sb, "fma(%.*s, %.*s, %.*s)", STR_ARG(arg(c, i->ops[2])), STR_ARG(arg(c, i->ops[3])), STR_ARG(arg(c, i->ops[4])));
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        return tg_fmt(g, TG_PREC_ADD, "%.*s * %.*s + %.*s", STR_ARG(tg_operand(g, i->ops[2], TG_PREC_MUL)),
            STR_ARG(tg_operand(g, i->ops[3], TG_PREC_MUL + 1)), STR_ARG(tg_operand(g, i->ops[4], TG_PREC_ADD + 1)));
    }
    for (int k = 0; k < SKCC_COUNTOF(funcs); k++) {
        if (funcs[k].op != op) {
            continue;
        }
        need(c, funcs[k].name, funcs[k].core, funcs[k].es);
        strbuf_t sb;
        sb_init(&sb, g->a);
        sb_printf(&sb, "%s(", funcs[k].name);
        for (int a = 2; a < i->num_ops; a++) {
            sb_printf(&sb, "%s%.*s", (a > 2) ? ", " : "", STR_ARG(arg(c, i->ops[a])));
        }
        sb_putc(&sb, ')');
        return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
    }
    tg_error(g, "internal error: GLSL.std.450 instruction %u", op);
    return tg_mk(STR("0"), TG_PREC_PRIMARY);
}

static const char* atomic_name(uint16_t op) {
    switch (op) {
        case SPV_OP_ATOMIC_EXCHANGE: return "Exchange";
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE: return "CompSwap";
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

static tg_expr_t atomic(gl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    const char* nm = atomic_name(i->op);
    need(c, "atomic functions", 430, 310);
    // value operands: compare-exchange has (value, comparator), GLSL wants (compare, data)
    str_t vals = (i->op == SPV_OP_ATOMIC_COMPARE_EXCHANGE) ? str_fmt(g->a, "%.*s, %.*s", STR_ARG(arg(c, i->ops[5])), STR_ARG(arg(c, i->ops[4])))
                                                            : arg(c, i->ops[3]);
    const spv_inst_t* p = def(c, i->ops[0]);
    if (p->op == SPV_OP_IMAGE_TEXEL_POINTER) {
        return tg_fmt(g, TG_PREC_POSTFIX, "imageAtomic%s(%.*s, %.*s, %.*s)", nm, STR_ARG(arg(c, p->ops[0])), STR_ARG(arg(c, p->ops[1])), STR_ARG(vals));
    }
    return tg_fmt(g, TG_PREC_POSTFIX, "atomic%s(%.*s, %.*s)", nm, STR_ARG(arg(c, i->ops[0])), STR_ARG(vals));
}

static tg_expr_t shuffle(gl_t* c, const spv_inst_t* i) {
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
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(base_name(c, i->type)));
    for (int k = 0; k < num; k++) {
        uint32_t s = i->ops[2 + k];
        uint32_t src = (s < (uint32_t)n0) ? i->ops[0] : i->ops[1];
        uint32_t comp = (s < (uint32_t)n0) ? s : (s - (uint32_t)n0);
        if (s == 0xFFFFFFFFu) {
            src = i->ops[0];
            comp = 0;
        }
        sb_printf(&sb, "%s%.*s.%s", k ? ", " : "", STR_ARG(tg_operand(g, src, TG_PREC_POSTFIX)), comp_name(comp));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

static tg_expr_t bitcast(gl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    uint32_t src_type = def(c, i->ops[0])->type;
    bool from_float = tg_is_float(g, src_type);
    bool to_float = tg_is_float(g, i->type);
    if (from_float && !to_float) {
        return call1(c, tg_is_signed(g, i->type) ? "floatBitsToInt" : "floatBitsToUint", i->ops[0]);
    }
    if (!from_float && to_float) {
        return call1(c, tg_is_signed(g, src_type) ? "intBitsToFloat" : "uintBitsToFloat", i->ops[0]);
    }
    return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(%.*s)", STR_ARG(base_name(c, i->type)), STR_ARG(arg(c, i->ops[0])));
}

static tg_expr_t select_expr(gl_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    uint32_t cond = i->ops[0];
    const spv_inst_t* cd = def(c, cond);
    if (is_vector(c, cond) && (cd->op == SPV_OP_COMPOSITE_CONSTRUCT)) {
        // splat of a scalar condition
        bool same = true;
        for (int k = 1; k < cd->num_ops; k++) {
            same &= (cd->ops[k] == cd->ops[0]);
        }
        if (same) {
            cond = cd->ops[0];
        }
    }
    if (!is_vector(c, cond)) {
        return tg_fmt(g, TG_PREC_TERNARY, "%.*s ? %.*s : %.*s", STR_ARG(tg_operand(g, cond, TG_PREC_LOR)), STR_ARG(tg_operand(g, i->ops[1], TG_PREC_ASSIGN)),
            STR_ARG(tg_operand(g, i->ops[2], TG_PREC_TERNARY)));
    }
    if (tg_is_float(g, i->type) || (!c->es && (c->version >= 450)) || (c->es && (c->version >= 310))) {
        return call3(c, "mix", i->ops[2], i->ops[1], cond);
    }
    // per component
    int n = tg_vec_size(g, i->type);
    str_t cs = tg_operand(g, cond, TG_PREC_POSTFIX);
    str_t ts = tg_operand(g, i->ops[1], TG_PREC_POSTFIX);
    str_t fs = tg_operand(g, i->ops[2], TG_PREC_POSTFIX);
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(base_name(c, i->type)));
    for (int k = 0; k < n; k++) {
        const char* cn = comp_name((uint32_t)k);
        sb_printf(&sb, "%s%.*s.%s ? %.*s.%s : %.*s.%s", k ? ", " : "", STR_ARG(cs), cn, STR_ARG(ts), cn, STR_ARG(fs), cn);
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

// vector logical and/or: bvecN(uvecN(a) op uvecN(b))
static tg_expr_t logical(gl_t* c, const spv_inst_t* i, const char* op, int prec) {
    if (!is_vector(c, i->ops[0])) {
        return binop(c, i, (op[0] == '&') ? "&&" : "||", prec);
    }
    int n = tg_vec_size(&c->g, i->type);
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "bvec%d(uvec%d(%.*s) %s uvec%d(%.*s))", n, n, STR_ARG(arg(c, i->ops[0])), op, n, STR_ARG(arg(c, i->ops[1])));
}

static tg_expr_t shift_right(gl_t* c, const spv_inst_t* i, bool arith) {
    tg_t* g = &c->g;
    uint32_t t = def(c, i->ops[0])->type;
    bool sgn = tg_is_signed(g, t);
    if (sgn == arith) {
        return binop(c, i, ">>", TG_PREC_SHIFT);
    }
    // shift with the other signedness
    int n = tg_vec_size(g, t);
    const char* to = arith ? ((n > 1) ? "ivec" : "int") : ((n > 1) ? "uvec" : "uint");
    const char* back = arith ? ((n > 1) ? "uvec" : "uint") : ((n > 1) ? "ivec" : "int");
    str_t ns = (n > 1) ? str_fmt(g->a, "%d", n) : STR("");
    return tg_fmt(g, TG_PREC_POSTFIX, "%s%.*s(%s%.*s(%.*s) >> %.*s)", back, STR_ARG(ns), to, STR_ARG(ns), STR_ARG(arg(c, i->ops[0])),
        STR_ARG(tg_operand(g, i->ops[1], TG_PREC_SHIFT + 1)));
}

static tg_expr_t expr(tg_t* g, const spv_inst_t* i) {
    gl_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_LOAD: {
            const refl_ub_t* ub = flat_ub(c, i->ops[0]);
            if (ub) {
                return flat_load(c, ub, i->ops[0]);
            }
            return tg_value(g, i->ops[0]);
        }
        case SPV_OP_ACCESS_CHAIN: {
            uint32_t type = tg_pointee(g, def(c, i->ops[0])->type)->id;
            str_t base = tg_operand(g, i->ops[0], TG_PREC_POSTFIX);
            return tg_mk(access(c, base, &type, &i->ops[1], i->num_ops - 1, false), TG_PREC_POSTFIX);
        }
        case SPV_OP_COMPOSITE_EXTRACT: {
            uint32_t type = def(c, i->ops[0])->type;
            str_t base = tg_operand(g, i->ops[0], TG_PREC_POSTFIX);
            return tg_mk(access(c, base, &type, &i->ops[1], i->num_ops - 1, true), TG_PREC_POSTFIX);
        }
        case SPV_OP_COMPOSITE_CONSTRUCT: {
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_printf(&sb, "%.*s(", STR_ARG(ctor_name(c, i->type)));
            for (int k = 0; k < i->num_ops; k++) {
                sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(arg(c, i->ops[k])));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        case SPV_OP_VECTOR_EXTRACT_DYNAMIC:
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s[%.*s]", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)),
                STR_ARG(index_expr(c, i->ops[1], TG_PREC_LOWEST)));
        case SPV_OP_VECTOR_SHUFFLE:
            return shuffle(c, i);
        case SPV_OP_COPY_OBJECT:
            return tg_value(g, i->ops[0]);
        case SPV_OP_TRANSPOSE:
            return call1(c, "transpose", i->ops[0]);
        case SPV_OP_SAMPLED_IMAGE:
        case SPV_OP_IMAGE:
            return tg_mk(sampled_name(c, i->id), TG_PREC_PRIMARY);
        case SPV_OP_CONVERT_F_TO_U:
        case SPV_OP_CONVERT_F_TO_S:
        case SPV_OP_CONVERT_S_TO_F:
        case SPV_OP_CONVERT_U_TO_F:
        case SPV_OP_F_CONVERT:
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(%.*s)", STR_ARG(base_name(c, i->type)), STR_ARG(arg(c, i->ops[0])));
        case SPV_OP_BITCAST:
            return bitcast(c, i);
        case SPV_OP_S_NEGATE:
        case SPV_OP_F_NEGATE:
            return tg_fmt(g, TG_PREC_UNARY, "-%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
        case SPV_OP_NOT:
            return tg_fmt(g, TG_PREC_UNARY, "~%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
        case SPV_OP_LOGICAL_NOT:
            if (is_vector(c, i->ops[0])) {
                return call1(c, "not", i->ops[0]);
            }
            return tg_fmt(g, TG_PREC_UNARY, "!%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
        case SPV_OP_I_ADD:
        case SPV_OP_F_ADD:
            return binop(c, i, "+", TG_PREC_ADD);
        case SPV_OP_I_SUB:
        case SPV_OP_F_SUB:
            return binop(c, i, "-", TG_PREC_ADD);
        case SPV_OP_I_MUL:
        case SPV_OP_F_MUL:
        case SPV_OP_VECTOR_TIMES_SCALAR:
        case SPV_OP_MATRIX_TIMES_SCALAR:
        case SPV_OP_VECTOR_TIMES_MATRIX:
        case SPV_OP_MATRIX_TIMES_VECTOR:
        case SPV_OP_MATRIX_TIMES_MATRIX:
            return binop(c, i, "*", TG_PREC_MUL);
        case SPV_OP_U_DIV:
        case SPV_OP_S_DIV:
        case SPV_OP_F_DIV:
            return binop(c, i, "/", TG_PREC_MUL);
        case SPV_OP_U_MOD:
        case SPV_OP_S_REM:
        case SPV_OP_S_MOD:
            return binop(c, i, "%", TG_PREC_MUL);
        case SPV_OP_F_MOD:
            return call2(c, "mod", i->ops[0], i->ops[1]);
        case SPV_OP_F_REM: {
            // a - b * trunc(a / b)
            str_t a = tg_operand(g, i->ops[0], TG_PREC_MUL);
            str_t b = tg_operand(g, i->ops[1], TG_PREC_MUL + 1);
            return tg_fmt(g, TG_PREC_ADD, "%.*s - %.*s * trunc(%.*s / %.*s)", STR_ARG(a), STR_ARG(b), STR_ARG(a), STR_ARG(b));
        }
        case SPV_OP_DOT:
            return call2(c, "dot", i->ops[0], i->ops[1]);
        case SPV_OP_OUTER_PRODUCT:
            return call2(c, "outerProduct", i->ops[0], i->ops[1]);
        case SPV_OP_ANY:
            return call1(c, "any", i->ops[0]);
        case SPV_OP_ALL:
            return call1(c, "all", i->ops[0]);
        case SPV_OP_IS_NAN:
            return call1(c, "isnan", i->ops[0]);
        case SPV_OP_IS_INF:
            return call1(c, "isinf", i->ops[0]);
        case SPV_OP_LOGICAL_EQUAL:
            return compare(c, i, "==", "equal");
        case SPV_OP_LOGICAL_NOT_EQUAL:
            return compare(c, i, "!=", "notEqual");
        case SPV_OP_LOGICAL_OR:
            return logical(c, i, "|", TG_PREC_LOR);
        case SPV_OP_LOGICAL_AND:
            return logical(c, i, "&", TG_PREC_LAND);
        case SPV_OP_SELECT:
            return select_expr(c, i);
        case SPV_OP_I_EQUAL:
        case SPV_OP_F_ORD_EQUAL:
            return compare(c, i, "==", "equal");
        case SPV_OP_I_NOT_EQUAL:
        case SPV_OP_F_ORD_NOT_EQUAL:
        case SPV_OP_F_UNORD_NOT_EQUAL:
            return compare(c, i, "!=", "notEqual");
        case SPV_OP_U_GREATER_THAN:
        case SPV_OP_S_GREATER_THAN:
        case SPV_OP_F_ORD_GREATER_THAN:
            return compare(c, i, ">", "greaterThan");
        case SPV_OP_U_GREATER_THAN_EQUAL:
        case SPV_OP_S_GREATER_THAN_EQUAL:
        case SPV_OP_F_ORD_GREATER_THAN_EQUAL:
            return compare(c, i, ">=", "greaterThanEqual");
        case SPV_OP_U_LESS_THAN:
        case SPV_OP_S_LESS_THAN:
        case SPV_OP_F_ORD_LESS_THAN:
            return compare(c, i, "<", "lessThan");
        case SPV_OP_U_LESS_THAN_EQUAL:
        case SPV_OP_S_LESS_THAN_EQUAL:
        case SPV_OP_F_ORD_LESS_THAN_EQUAL:
            return compare(c, i, "<=", "lessThanEqual");
        case SPV_OP_SHIFT_LEFT_LOGICAL:
            return binop(c, i, "<<", TG_PREC_SHIFT);
        case SPV_OP_SHIFT_RIGHT_LOGICAL:
            return shift_right(c, i, false);
        case SPV_OP_SHIFT_RIGHT_ARITHMETIC:
            return shift_right(c, i, true);
        case SPV_OP_BITWISE_OR:
            return binop(c, i, "|", TG_PREC_BOR);
        case SPV_OP_BITWISE_XOR:
            return binop(c, i, "^", TG_PREC_BXOR);
        case SPV_OP_BITWISE_AND:
            return binop(c, i, "&", TG_PREC_BAND);
        case SPV_OP_BIT_FIELD_INSERT:
            need(c, "bitfieldInsert", 400, 310);
            return tg_fmt(g, TG_PREC_POSTFIX, "bitfieldInsert(%.*s, %.*s, %.*s, %.*s)", STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])),
                STR_ARG(arg(c, i->ops[2])), STR_ARG(arg(c, i->ops[3])));
        case SPV_OP_BIT_FIELD_S_EXTRACT:
        case SPV_OP_BIT_FIELD_U_EXTRACT:
            need(c, "bitfieldExtract", 400, 310);
            return call3(c, "bitfieldExtract", i->ops[0], i->ops[1], i->ops[2]);
        case SPV_OP_BIT_REVERSE:
            need(c, "bitfieldReverse", 400, 310);
            return call1(c, "bitfieldReverse", i->ops[0]);
        case SPV_OP_BIT_COUNT:
            need(c, "bitCount", 400, 310);
            return call1(c, "bitCount", i->ops[0]);
        case SPV_OP_DPDX:
        case SPV_OP_DPDX_FINE:
        case SPV_OP_DPDX_COARSE:
            return call1(c, "dFdx", i->ops[0]);
        case SPV_OP_DPDY:
        case SPV_OP_DPDY_FINE:
        case SPV_OP_DPDY_COARSE:
            return call1(c, "dFdy", i->ops[0]);
        case SPV_OP_FWIDTH:
        case SPV_OP_FWIDTH_FINE:
        case SPV_OP_FWIDTH_COARSE:
            return call1(c, "fwidth", i->ops[0]);
        case SPV_OP_EXT_INST:
            return ext_inst(c, i);
        case SPV_OP_ARRAY_LENGTH: {
            uint32_t type = tg_pointee(g, def(c, i->ops[0])->type)->id;
            str_t base = tg_operand(g, i->ops[0], TG_PREC_POSTFIX);
            uint32_t member = i->ops[1];
            return tg_fmt(g, TG_PREC_POSTFIX, "uint(%.*s.length())", STR_ARG(access(c, base, &type, &member, 1, true)));
        }
        case SPV_OP_FUNCTION_CALL: {
            const spv_inst_t* ft = def(c, def(c, i->ops[0])->ops[1]);
            strbuf_t sb;
            sb_init(&sb, g->a);
            sb_printf(&sb, "%.*s(", STR_ARG(tg_name(g, i->ops[0])));
            for (int k = 1; k < i->num_ops; k++) {
                if (tg_is_opaque(g, tg_pointee(g, ft->ops[k])->id)) {
                    tg_error(g, "functions with texture or sampler parameters are not supported yet");
                }
                sb_printf(&sb, "%s%.*s", (k > 1) ? ", " : "", STR_ARG(arg(c, i->ops[k])));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        case SPV_OP_VARIABLE:
        case SPV_OP_FUNCTION_PARAMETER:
            return tg_mk(tg_name(g, i->id), TG_PREC_PRIMARY);
        case SPV_OP_IMAGE_TEXEL_POINTER:
            return tg_mk(STR("INVALID"), TG_PREC_PRIMARY);
        default:
            if (atomic_name(i->op)) {
                return atomic(c, i);
            }
            if ((i->op >= SPV_OP_IMAGE_SAMPLE_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_QUERY_SAMPLES)) {
                return image_op(c, i);
            }
            tg_error(g, "internal error: %s in GLSL output", spv_op_name(i->op));
            return tg_mk(STR("0"), TG_PREC_PRIMARY);
    }
}

// --- statements ---

static int kind(tg_t* g, const spv_inst_t* i) {
    switch (i->op) {
        case SPV_OP_COMPOSITE_INSERT:
        case SPV_OP_VECTOR_INSERT_DYNAMIC:
        case SPV_OP_I_ADD_CARRY:
        case SPV_OP_I_SUB_BORROW:
        case SPV_OP_U_MUL_EXTENDED:
        case SPV_OP_S_MUL_EXTENDED:
            return TG_CUSTOM;
        case SPV_OP_EXT_INST:
            return ((i->ops[1] == SPV_GLSL_MODF_STRUCT) || (i->ops[1] == SPV_GLSL_FREXP_STRUCT)) ? TG_CUSTOM : -1;
        default:
            return -1;
    }
}

static void stmt(tg_t* g, const spv_inst_t* i) {
    gl_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_STORE: {
            str_t p = tg_value(g, i->ops[0]).s;
            tg_line(g, "%.*s = %.*s;", STR_ARG(p), STR_ARG(arg(c, i->ops[1])));
            return;
        }
        case SPV_OP_IMAGE_WRITE:
            need(c, "imageStore", 420, 310);
            tg_line(g, "imageStore(%.*s, %.*s, %.*s);", STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])), STR_ARG(arg(c, i->ops[2])));
            return;
        case SPV_OP_CONTROL_BARRIER:
            tg_line(g, "barrier();");
            return;
        case SPV_OP_MEMORY_BARRIER: {
            uint32_t scope = 0, sem = 0;
            tg_const_u32(g, i->ops[0], &scope);
            tg_const_u32(g, i->ops[1], &sem);
            uint32_t mem = sem & (SPV_SEM_UNIFORM_MEMORY | SPV_SEM_WORKGROUP_MEMORY | SPV_SEM_IMAGE_MEMORY | SPV_SEM_ATOMIC_COUNTER_MEMORY);
            if (mem == SPV_SEM_WORKGROUP_MEMORY) {
                tg_line(g, "memoryBarrierShared();");
            } else if (mem == SPV_SEM_UNIFORM_MEMORY) {
                tg_line(g, "memoryBarrierBuffer();");
            } else if (mem == SPV_SEM_IMAGE_MEMORY) {
                tg_line(g, "memoryBarrierImage();");
            } else if (mem == SPV_SEM_ATOMIC_COUNTER_MEMORY) {
                tg_line(g, "memoryBarrierAtomicCounter();");
            } else if (scope == SPV_SCOPE_WORKGROUP) {
                tg_line(g, "groupMemoryBarrier();");
            } else {
                tg_line(g, "memoryBarrier();");
            }
            return;
        }
        case SPV_OP_COMPOSITE_INSERT: {
            str_t name = tg_custom_decl(g, i, arg(c, i->ops[1]));
            uint32_t type = i->type;
            str_t lhs = access(c, name, &type, &i->ops[2], i->num_ops - 2, true);
            tg_line(g, "%.*s = %.*s;", STR_ARG(lhs), STR_ARG(arg(c, i->ops[0])));
            return;
        }
        case SPV_OP_VECTOR_INSERT_DYNAMIC: {
            str_t name = tg_custom_decl(g, i, arg(c, i->ops[0]));
            tg_line(g, "%.*s[%.*s] = %.*s;", STR_ARG(name), STR_ARG(index_expr(c, i->ops[2], TG_PREC_LOWEST)), STR_ARG(arg(c, i->ops[1])));
            return;
        }
        case SPV_OP_I_ADD_CARRY:
        case SPV_OP_I_SUB_BORROW: {
            need(c, (i->op == SPV_OP_I_ADD_CARRY) ? "uaddCarry" : "usubBorrow", 400, 310);
            str_t n = tg_custom_decl(g, i, STR(""));
            tg_line(g, "%.*s._m0 = %s(%.*s, %.*s, %.*s._m1);", STR_ARG(n), (i->op == SPV_OP_I_ADD_CARRY) ? "uaddCarry" : "usubBorrow",
                STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])), STR_ARG(n));
            return;
        }
        case SPV_OP_U_MUL_EXTENDED:
        case SPV_OP_S_MUL_EXTENDED: {
            const char* fn = (i->op == SPV_OP_U_MUL_EXTENDED) ? "umulExtended" : "imulExtended";
            need(c, fn, 400, 310);
            str_t n = tg_custom_decl(g, i, STR(""));
            tg_line(g, "%s(%.*s, %.*s, %.*s._m1, %.*s._m0);", fn, STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])), STR_ARG(n), STR_ARG(n));
            return;
        }
        case SPV_OP_EXT_INST: {
            bool modf = (i->ops[1] == SPV_GLSL_MODF_STRUCT);
            if (!modf) {
                need(c, "frexp", 400, 310);
            }
            str_t n = tg_custom_decl(g, i, STR(""));
            tg_line(g, "%.*s._m0 = %s(%.*s, %.*s._m1);", STR_ARG(n), modf ? "modf" : "frexp", STR_ARG(arg(c, i->ops[2])), STR_ARG(n));
            return;
        }
        default:
            tg_error(g, "internal error: statement %s in GLSL output", spv_op_name(i->op));
            return;
    }
}

static void before_return(tg_t* g) {
    gl_t* c = CTX(g);
    if ((c->stage != STAGE_VS) || !c->pos_var) {
        return;
    }
    if (c->opts & INPUT_OPT_FIXUP_CLIPSPACE) {
        tg_line(g, "gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;");
    }
    if (c->opts & INPUT_OPT_FLIP_VERT_Y) {
        tg_line(g, "gl_Position.y = -gl_Position.y;");
    }
}

static bool reserved(str_t s) {
    static const char* words[] = {
        "input", "output", "filter", "sizeof", "cast", "namespace", "using", "public", "static", "extern", "external", "interface",
        "long", "short", "half", "fixed", "unsigned", "superp", "inline", "noinline", "class", "union", "enum", "typedef", "template",
        "this", "packed", "resource", "goto", "asm", "volatile", "sample", "patch", "active", "common", "partition", "main",
        "texture", "buffer", "shared", "coherent", "restrict", "readonly", "writeonly", "precision", "highp", "mediump", "lowp",
        "attribute", "varying", "subroutine", "dvec2", "dvec3", "dvec4", "double",
    };
    for (int i = 0; i < SKCC_COUNTOF(words); i++) {
        if (str_eq_cstr(s, words[i])) {
            return true;
        }
    }
    return false;
}

// --- module level ---

static const char* builtin_name(uint32_t b) {
    switch (b) {
        case SPV_BUILTIN_POSITION: return "gl_Position";
        case SPV_BUILTIN_POINT_SIZE: return "gl_PointSize";
        case SPV_BUILTIN_CLIP_DISTANCE: return "gl_ClipDistance";
        case SPV_BUILTIN_CULL_DISTANCE: return "gl_CullDistance";
        case SPV_BUILTIN_PRIMITIVE_ID: return "gl_PrimitiveID";
        case SPV_BUILTIN_LAYER: return "gl_Layer";
        case SPV_BUILTIN_VIEWPORT_INDEX: return "gl_ViewportIndex";
        case SPV_BUILTIN_FRAG_COORD: return "gl_FragCoord";
        case SPV_BUILTIN_POINT_COORD: return "gl_PointCoord";
        case SPV_BUILTIN_FRONT_FACING: return "gl_FrontFacing";
        case SPV_BUILTIN_SAMPLE_ID: return "gl_SampleID";
        case SPV_BUILTIN_SAMPLE_POSITION: return "gl_SamplePosition";
        case SPV_BUILTIN_SAMPLE_MASK: return "gl_SampleMask";
        case SPV_BUILTIN_FRAG_DEPTH: return "gl_FragDepth";
        case SPV_BUILTIN_HELPER_INVOCATION: return "gl_HelperInvocation";
        case SPV_BUILTIN_NUM_WORKGROUPS: return "gl_NumWorkGroups";
        case SPV_BUILTIN_WORKGROUP_SIZE: return "gl_WorkGroupSize";
        case SPV_BUILTIN_WORKGROUP_ID: return "gl_WorkGroupID";
        case SPV_BUILTIN_LOCAL_INVOCATION_ID: return "gl_LocalInvocationID";
        case SPV_BUILTIN_GLOBAL_INVOCATION_ID: return "gl_GlobalInvocationID";
        case SPV_BUILTIN_LOCAL_INVOCATION_INDEX: return "gl_LocalInvocationIndex";
        case SPV_BUILTIN_VERTEX_INDEX: return "gl_VertexID";
        case SPV_BUILTIN_INSTANCE_INDEX: return "gl_InstanceID";
        default: return 0;
    }
}

// version checks and extensions of built-in variables
static void builtin_version(gl_t* c, uint32_t bi, const char* name) {
    switch (bi) {
        case SPV_BUILTIN_SAMPLE_ID:
        case SPV_BUILTIN_SAMPLE_POSITION:
        case SPV_BUILTIN_SAMPLE_MASK:
            if (need(c, name, 400, 300) && c->es && (c->version < 320)) {
                c->sample_vars = true;
            }
            break;
        case SPV_BUILTIN_HELPER_INVOCATION:
            need(c, name, 450, 310);
            break;
        case SPV_BUILTIN_CLIP_DISTANCE:
            need(c, name, 130, 0);
            break;
        case SPV_BUILTIN_CULL_DISTANCE:
            need(c, name, 450, 0);
            break;
        case SPV_BUILTIN_LAYER:
        case SPV_BUILTIN_VIEWPORT_INDEX:
            if (c->stage != STAGE_FS) {
                tg_error(&c->g, "%s is not supported in this shader stage", name);
            }
            need(c, name, 430, 0);
            break;
        case SPV_BUILTIN_PRIMITIVE_ID:
            need(c, name, 150, 0);
            break;
        default:
            break;
    }
}

static bool in_iface(const gl_t* c, uint32_t id) {
    for (int i = 0; i < c->num_iface; i++) {
        if (c->iface[i] == id) {
            return true;
        }
    }
    return false;
}

// names that the reflection and the other stage depend on
static void fix_names(gl_t* c, const bool* used) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    for (const spv_inst_t* v = g->m->sections[SPV_SEC_GLOBALS].first; v; v = v->next) {
        if (v->op != SPV_OP_VARIABLE) {
            continue;
        }
        uint32_t bi;
        if (tg_deco(g, v->id, SPV_DECO_BUILT_IN, &bi)) {
            const char* n = builtin_name(bi);
            if (!n) {
                tg_error(g, "built-in variable %.*s is not supported by %s", STR_ARG(tg_opname(g, v->id)), slang_name(c->slang));
                n = "INVALID";
            }
            tg_fix_name(g, v->id, str_from_cstr(n));
            builtin_version(c, bi, n);
            if (bi == SPV_BUILTIN_POSITION) {
                c->pos_var = v->id;
            }
            continue;
        }
        if ((v->ops[0] == SPV_SC_INPUT) || (v->ops[0] == SPV_SC_OUTPUT)) {
            if (in_iface(c, v->id)) {
                tg_fix_name(g, v->id, tg_opname(g, v->id));
            }
            continue;
        }
        if (!used[v->id]) {
            continue;
        }
        const refl_ub_t* ub = refl_find_ub(b, v->id);
        if (ub) {
            uint32_t st = tg_pointee(g, v->type)->id;
            if (ub->flattened) {
                tg_fix_name(g, v->id, ub->name);
            } else {
                tg_fix_name(g, st, ub->name);
                tg_fix_name(g, v->id, ub->inst_name);
            }
            continue;
        }
        const refl_sbuf_t* sb = refl_find_sbuf(b, v->id);
        if (sb) {
            tg_fix_name(g, tg_pointee(g, v->type)->id, sb->name);
            tg_fix_name(g, v->id, sb->inst_name);
            continue;
        }
        const refl_simg_t* si = refl_find_simg(b, v->id);
        if (si) {
            tg_fix_name(g, v->id, si->name);
        }
    }
    for (int i = 0; i < b->pairs.len; i++) {
        arr_push(g->a, &g->used_names, b->pairs.items[i].name);
    }
}

static void interp_quals(gl_t* c, strbuf_t* sb, uint32_t id, int member) {
    tg_t* g = &c->g;
    static const struct {
        spv_decoration_t deco;
        const char* name;
        int core, es;
    } quals[] = {
        { SPV_DECO_INVARIANT, "invariant", 110, 300 }, { SPV_DECO_FLAT, "flat", 130, 300 },
        { SPV_DECO_NO_PERSPECTIVE, "noperspective", 130, 0 }, { SPV_DECO_CENTROID, "centroid", 130, 300 },
        { SPV_DECO_SAMPLE, "sample", 400, 0 },
    };
    for (int k = 0; k < SKCC_COUNTOF(quals); k++) {
        bool has = (member < 0) ? tg_deco(g, id, quals[k].deco, 0) : tg_member_deco(g, id, member, quals[k].deco, 0);
        if (has) {
            need(c, quals[k].name, quals[k].core, quals[k].es);
            sb_printf(sb, "%s ", quals[k].name);
        }
    }
}

static void struct_decl(gl_t* c, const spv_inst_t* st) {
    tg_t* g = &c->g;
    tg_line(g, "struct %.*s", STR_ARG(tg_name(g, st->id)));
    tg_line(g, "{");
    g->indent++;
    for (int k = 0; k < st->num_ops; k++) {
        str_t d = decl(g, st->ops[k], tg_member_name(g, st->id, k));
        tg_line(g, "%.*s;", STR_ARG(d));
    }
    g->indent--;
    tg_line(g, "};");
    tg_line(g, "");
}

// the struct types that need a declaration, in module order
static void struct_decls(gl_t* c, const bool* used) {
    tg_t* g = &c->g;
    uint32_t n = g->bound + 1;
    bool* skip = ARENA_NEW_N(g->a, bool, n);
    memset(skip, 0, n);
    for (const spv_inst_t* v = g->m->sections[SPV_SEC_GLOBALS].first; v; v = v->next) {
        if (v->op != SPV_OP_VARIABLE) {
            continue;
        }
        const spv_inst_t* t = tg_pointee(g, v->type);
        while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
            t = def(c, t->ops[0]);
        }
        if (!t || (t->op != SPV_OP_TYPE_STRUCT)) {
            continue;
        }
        bool block = tg_deco(g, t->id, SPV_DECO_BLOCK, 0) || tg_deco(g, t->id, SPV_DECO_BUFFER_BLOCK, 0);
        if (!block) {
            continue;
        }
        const refl_ub_t* ub = used[v->id] ? refl_find_ub(&c->refl->bindings, v->id) : 0;
        if (!ub || ub->flattened) {
            skip[t->id] = true;
        }
    }
    for (const spv_inst_t* t = g->m->sections[SPV_SEC_GLOBALS].first; t; t = t->next) {
        if ((t->op == SPV_OP_TYPE_STRUCT) && !skip[t->id]) {
            struct_decl(c, t);
        }
    }
}

static void global_decls(gl_t* c, const bool* used) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    bool any = false;
    // uniform blocks
    for (int k = 0; k < b->ubs.len; k++) {
        const refl_ub_t* ub = &b->ubs.items[k];
        if (ub->flattened) {
            const spv_inst_t* st = tg_pointee(g, def(c, ub->var)->type);
            const spv_inst_t* e = def(c, st->ops[0]);
            while (e->op == SPV_OP_TYPE_ARRAY) {
                e = def(c, e->ops[0]);
            }
            bool is_int = (tg_scalar_type(g, e->id)->op == SPV_OP_TYPE_INT);
            int rows = (ub->layout.size + 15) / 16;
            tg_line(g, "uniform %s%s %.*s[%d];", (c->es && (c->stage == STAGE_FS)) ? "highp " : "", is_int ? "ivec4" : "vec4", STR_ARG(ub->name), rows);
        } else {
            str_t d = decl(g, tg_pointee(g, def(c, ub->var)->type)->id, ub->inst_name);
            tg_line(g, "uniform %.*s;", STR_ARG(d));
        }
        any = true;
    }
    // storage buffers
    for (int k = 0; k < b->sbufs.len; k++) {
        const refl_sbuf_t* sb = &b->sbufs.items[k];
        need(c, "storage buffers", 430, 310);
        const spv_inst_t* st = tg_pointee(g, def(c, sb->var)->type);
        tg_line(g, "layout(binding = %d, std430) %sbuffer %.*s", sb->glsl_binding, sb->readonly ? "readonly " : "", STR_ARG(tg_name(g, st->id)));
        tg_line(g, "{");
        g->indent++;
        for (int m = 0; m < st->num_ops; m++) {
            str_t d = decl(g, st->ops[m], tg_member_name(g, st->id, m));
            tg_line(g, "%.*s;", STR_ARG(d));
        }
        g->indent--;
        tg_line(g, "} %.*s;", STR_ARG(sb->inst_name));
        any = true;
    }
    // storage images
    for (int k = 0; k < b->simgs.len; k++) {
        const refl_simg_t* si = &b->simgs.items[k];
        need(c, "storage images", 430, 310);
        const spv_inst_t* it = tg_pointee(g, def(c, si->var)->type);
        const char* fmt = spv_image_format_name(it->ops[6]);
        static const uint32_t es_formats[] = { 1, 2, 3, 4, 5, 21, 22, 23, 24, 30, 31, 32, 33 };
        bool es_ok = false;
        for (int f = 0; f < SKCC_COUNTOF(es_formats); f++) {
            es_ok |= (it->ops[6] == es_formats[f]);
        }
        if (c->es && !es_ok) {
            tg_error(g, "storage image format '%s' is not supported by %s", fmt ? fmt : "unknown", slang_name(c->slang));
        }
        tg_line(g, "layout(binding = %d, %s) uniform %s%s%.*s %.*s;", si->glsl_binding, fmt ? fmt : "INVALID", si->writeonly ? "writeonly " : "",
            precision(c, it->id), STR_ARG(base_name(c, it->id)), STR_ARG(si->name));
        any = true;
    }
    // combined image samplers
    for (int k = 0; k < b->pairs.len; k++) {
        const refl_pair_t* p = &b->pairs.items[k];
        const spv_inst_t* it = tg_pointee(g, def(c, p->tex_var)->type);
        tg_line(g, "uniform %s%.*s %.*s;", c->es ? "highp " : "", STR_ARG(opaque_name(c, it, true, p->shadow)), STR_ARG(p->name));
        any = true;
    }
    if (any) {
        tg_line(g, "");
    }
    // private and shared variables
    any = false;
    for (const spv_inst_t* v = g->m->sections[SPV_SEC_GLOBALS].first; v; v = v->next) {
        if ((v->op != SPV_OP_VARIABLE) || !used[v->id] || ((v->ops[0] != SPV_SC_PRIVATE) && (v->ops[0] != SPV_SC_WORKGROUP))) {
            continue;
        }
        str_t d = decl(g, tg_pointee(g, v->type)->id, tg_name(g, v->id));
        const char* sh = (v->ops[0] == SPV_SC_WORKGROUP) ? "shared " : "";
        if (v->num_ops > 1) {
            tg_line(g, "%s%.*s = %.*s;", sh, STR_ARG(d), STR_ARG(tg_value(g, v->ops[1]).s));
        } else {
            tg_line(g, "%s%.*s;", sh, STR_ARG(d));
        }
        any = true;
    }
    if (any) {
        tg_line(g, "");
    }
    // inputs and outputs
    any = false;
    for (int k = 0; k < c->num_iface; k++) {
        const spv_inst_t* v = def(c, c->iface[k]);
        uint32_t bi;
        if (tg_deco(g, v->id, SPV_DECO_BUILT_IN, &bi)) {
            if (tg_deco(g, v->id, SPV_DECO_INVARIANT, 0)) {
                tg_line(g, "invariant %.*s;", STR_ARG(tg_name(g, v->id)));
            }
            continue;
        }
        const spv_inst_t* t = tg_pointee(g, v->type);
        if (t->op == SPV_OP_TYPE_STRUCT) {
            tg_error(g, "interface blocks are not supported by %s", slang_name(c->slang));
            continue;
        }
        bool in = (v->ops[0] == SPV_SC_INPUT);
        uint32_t loc = 0, index = 0;
        tg_deco(g, v->id, SPV_DECO_LOCATION, &loc);
        bool varying = (in && (c->stage == STAGE_FS)) || (!in && (c->stage == STAGE_VS));
        strbuf_t sb;
        sb_init(&sb, g->a);
        if (!varying || !c->es || (c->version >= 310)) {
            if (tg_deco(g, v->id, SPV_DECO_INDEX, &index)) {
                need(c, "dual-source blending", 330, 0);
                sb_printf(&sb, "layout(location = %u, index = %u) ", loc, index);
            } else {
                sb_printf(&sb, "layout(location = %u) ", loc);
            }
        }
        interp_quals(c, &sb, v->id, -1);
        sb_printf(&sb, "%s %.*s;", in ? "in" : "out", STR_ARG(decl(g, t->id, tg_name(g, v->id))));
        tg_line(g, "%.*s", STR_ARG(sb_str(&sb)));
        any = true;
    }
    if (any) {
        tg_line(g, "");
    }
}

static void func_signature(gl_t* c, const spv_func_t* f, bool proto) {
    tg_t* g = &c->g;
    strbuf_t sb;
    sb_init(&sb, g->a);
    // ES: the return value needs a precision too (default is mediump in fragment shaders)
    sb_printf(&sb, "%s%.*s %.*s(", precision(c, f->def->type), STR_ARG(ctor_name(c, f->def->type)), STR_ARG(tg_name(g, f->def->id)));
    int k = 0;
    for (const spv_inst_t* p = f->params.first; p; p = p->next, k++) {
        const spv_inst_t* pt = def(c, p->type);
        if ((pt->op != SPV_OP_TYPE_POINTER) || tg_is_opaque(g, pt->ops[1])) {
            tg_error(g, "functions with texture or sampler parameters are not supported yet");
            continue;
        }
        sb_printf(&sb, "%sinout %.*s", k ? ", " : "", STR_ARG(decl(g, pt->ops[1], tg_name(g, p->id))));
    }
    sb_printf(&sb, ")%s", proto ? ";" : "");
    tg_line(g, "%.*s", STR_ARG(sb_str(&sb)));
}

bool glsl_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang, uint32_t opts) {
    gl_t c;
    memset(&c, 0, sizeof(c));
    c.refl = refl;
    c.slang = slang;
    c.opts = opts;
    c.stage = refl->stage;
    switch (slang) {
        case SLANG_GLSL410: c.version = 410; break;
        case SLANG_GLSL430: c.version = 430; break;
        case SLANG_GLSL300ES: c.version = 300; c.es = true; break;
        case SLANG_GLSL310ES: c.version = 310; c.es = true; break;
        default: SKCC_UNREACHABLE(); break;
    }
    strbuf_t sb;
    sb_init(&sb, a);
    tg_hooks_t hooks = { expr, constant, stmt, decl, kind, before_return, reserved };
    tg_init(&c.g, a, d, loc, m, &sb, &hooks, &c);
    tg_t* g = &c.g;

    // entry point and interface
    const spv_inst_t* ep = m->sections[SPV_SEC_ENTRY_POINT].first;
    if (!ep) {
        tg_error(g, "internal error: no entry point");
        return false;
    }
    c.entry = ep->ops[1];
    int k = 2;
    while ((k < ep->num_ops) && memchr(&ep->ops[k], 0, 4) == 0) {
        k++;
    }
    k++;
    c.iface = (uint32_t*)&ep->ops[k];
    c.num_iface = ep->num_ops - k;
    if (c.stage == STAGE_CS) {
        need(&c, "compute shaders", 430, 310);
    }

    // used globals
    uint32_t n = m->bound + 1;
    bool* used = ARENA_NEW_N(a, bool, n);
    memset(used, 0, n);
    int idx[64];
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                // texel pointers are only used by image atomics (core in ES 3.2)
                c.image_atomics |= c.es && (i->op == SPV_OP_IMAGE_TEXEL_POINTER);
                int* ix = (i->num_ops <= 64) ? idx : ARENA_NEW_N(a, int, i->num_ops);
                int num = spv_id_operands(i, ix);
                for (int j = 0; j < num; j++) {
                    if (i->ops[ix[j]] < n) {
                        used[i->ops[ix[j]]] = true;
                    }
                }
            }
        }
    }
    fix_names(&c, used);
    tg_assign_names(g);

    // header
    if (c.es) {
        tg_line(g, "#version %d es", c.version);
    } else {
        tg_line(g, "#version %d", c.version);
    }
    if (c.sample_vars) {
        tg_line(g, "#extension GL_OES_sample_variables : require");
    }
    if (c.image_atomics) {
        tg_line(g, "#extension GL_OES_shader_image_atomic : require");
    }
    if (c.es && (c.stage == STAGE_FS)) {
        tg_line(g, "precision mediump float;");
        tg_line(g, "precision highp int;");
    } else if (c.es && (c.stage == STAGE_CS)) {
        tg_line(g, "precision highp float;");
        tg_line(g, "precision highp int;");
    }
    if (c.stage == STAGE_CS) {
        tg_line(g, "layout(local_size_x = %d, local_size_y = %d, local_size_z = %d) in;", refl->wg_size[0], refl->wg_size[1], refl->wg_size[2]);
    }
    for (const spv_inst_t* em = m->sections[SPV_SEC_EXECUTION_MODE].first; em; em = em->next) {
        if (em->ops[1] == SPV_MODE_EARLY_FRAGMENT_TESTS) {
            need(&c, "early_fragment_tests", 420, 310);
            tg_line(g, "layout(early_fragment_tests) in;");
        }
    }
    tg_line(g, "");
    struct_decls(&c, used);
    global_decls(&c, used);

    // functions: prototypes first, the entry point last
    bool protos = false;
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        if (f->def->id != c.entry) {
            func_signature(&c, f, true);
            protos = true;
        }
    }
    if (protos) {
        tg_line(g, "");
    }
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        if (f->def->id != c.entry) {
            func_signature(&c, f, false);
            tg_function_body(g, f, false);
            tg_line(g, "");
        }
    }
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        if (f->def->id == c.entry) {
            tg_line(g, "void main()");
            tg_function_body(g, f, true);
            tg_line(g, "");
        }
    }
    *out = sb_str(&sb);
    return g->ok;
}
