// LLM maintained
#include "back/wgsl.h"
#include "back/textgen.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    tg_t g;
    const refl_stage_t* refl;
    slang_t slang;
    stage_t stage;
    bool has_in, has_out;
    str_t mask_in, mask_out;    // gl_SampleMaskIn, gl_SampleMask: local arrays
    bool dual_source;           // a fragment output with Index 1 (@blend_src)
    uint64_t* atomic_member;    // by struct id: one bit per member that holds atomics
    bool* atomic_var;           // by variable id: the variable holds atomics
    const char* reported[16];   // features with an error already
    int num_reported;
} wg_t;

#define CTX(g) ((wg_t*)(g)->user)

// error once per feature when ok is false
static bool need(wg_t* c, const char* feature, bool ok) {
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

static const spv_inst_t* def(wg_t* c, uint32_t id) {
    return tg_def(&c->g, id);
}

static str_t arg(wg_t* c, uint32_t id) {
    return tg_value(&c->g, id).s;
}

// --- types ---

static const char* scalar_name(wg_t* c, uint32_t type) {
    const spv_inst_t* s = tg_scalar_type(&c->g, type);
    switch (s ? s->op : 0) {
        case SPV_OP_TYPE_BOOL: return "bool";
        case SPV_OP_TYPE_INT:
            need(c, "64-bit integers", s->ops[0] != 64);
            return s->ops[1] ? "i32" : "u32";
        case SPV_OP_TYPE_FLOAT:
            need(c, "double", s->ops[0] != 64);
            return "f32";
        default: return "INVALID";
    }
}

// type name; atomic: integer scalars (also in arrays) become atomic<T>
static str_t type_str(wg_t* c, uint32_t type, bool atomic) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, type);
    switch (t ? t->op : 0) {
        case SPV_OP_TYPE_VOID: return STR("void");
        case SPV_OP_TYPE_BOOL:
        case SPV_OP_TYPE_FLOAT: return str_from_cstr(scalar_name(c, type));
        case SPV_OP_TYPE_INT:
            return atomic ? str_fmt(g->a, "atomic<%s>", scalar_name(c, type)) : str_from_cstr(scalar_name(c, type));
        case SPV_OP_TYPE_VECTOR: {
            const char* s = scalar_name(c, type);
            if (s[0] == 'b') {
                return str_fmt(g->a, "vec%u<bool>", t->ops[1]);
            }
            return str_fmt(g->a, "vec%u%c", t->ops[1], s[0] == 'f' ? 'f' : s[0]);
        }
        case SPV_OP_TYPE_MATRIX:
            scalar_name(c, type);
            return str_fmt(g->a, "mat%ux%df", t->ops[1], tg_vec_size(g, t->ops[0]));
        case SPV_OP_TYPE_ARRAY: {
            uint32_t n = 1;
            tg_const_u32(g, t->ops[1], &n);
            return str_fmt(g->a, "array<%.*s, %u>", STR_ARG(type_str(c, t->ops[0], atomic)), n);
        }
        case SPV_OP_TYPE_RUNTIME_ARRAY: return str_fmt(g->a, "array<%.*s>", STR_ARG(type_str(c, t->ops[0], atomic)));
        case SPV_OP_TYPE_STRUCT: return tg_name(g, t->id);
        default:
            tg_error(g, "internal error: type %s in WGSL output", t ? spv_op_name(t->op) : "?");
            return STR("INVALID");
    }
}

static str_t type_name(tg_t* g, uint32_t type) {
    return type_str(CTX(g), type, false);
}

static str_t decl(tg_t* g, uint32_t type, str_t name) {
    return str_fmt(g->a, "var %.*s : %.*s", STR_ARG(name), STR_ARG(type_str(CTX(g), type, false)));
}

static bool is_aggregate(wg_t* c, uint32_t type) {
    const spv_inst_t* t = def(c, type);
    return t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_STRUCT));
}

// "vecN<s>" or "s" with the vector size of type
static str_t with_size(wg_t* c, uint32_t type, const char* s) {
    int n = tg_vec_size(&c->g, type);
    if (n == 1) {
        return str_from_cstr(s);
    }
    return str_fmt(c->g.a, "vec%d%c", n, s[0] == 'f' ? 'f' : s[0]);
}

// a literal as a value of the size of type: "lit" or "vecNu(lit)"
static str_t splat(wg_t* c, uint32_t type, const char* s, const char* lit) {
    if (tg_vec_size(&c->g, type) == 1) {
        return str_from_cstr(lit);
    }
    return str_fmt(c->g.a, "%.*s(%s)", STR_ARG(with_size(c, type, s)), lit);
}

// --- constants ---

static tg_expr_t scalar_const(wg_t* c, const spv_inst_t* t, const uint32_t* v) {
    tg_t* g = &c->g;
    if (t->op == SPV_OP_TYPE_FLOAT) {
        if (!need(c, "double", t->ops[0] != 64)) {
            return tg_mk(STR("0.0f"), TG_PREC_PRIMARY);
        }
        float f;
        memcpy(&f, v, 4);
        if (isnan(f) || isinf(f)) {
            return tg_fmt(g, TG_PREC_POSTFIX, "bitcast<f32>(0x%08xu)", v[0]);
        }
        str_t s = tg_float_literal(g, f);
        return tg_fmt(g, (s.ptr[0] == '-') ? TG_PREC_UNARY : TG_PREC_PRIMARY, "%.*sf", STR_ARG(s));
    }
    if (t->op == SPV_OP_TYPE_INT) {
        if (!need(c, "64-bit integers", t->ops[0] != 64)) {
            return tg_mk(STR("0i"), TG_PREC_PRIMARY);
        }
        if (t->ops[1]) {
            int32_t i = (int32_t)v[0];
            if (i == INT32_MIN) {
                return tg_mk(STR("i32(-2147483648)"), TG_PREC_POSTFIX);
            }
            return tg_fmt(g, (i < 0) ? TG_PREC_UNARY : TG_PREC_PRIMARY, "%di", i);
        }
        return tg_fmt(g, TG_PREC_PRIMARY, "%uu", v[0]);
    }
    return tg_mk(v[0] ? STR("true") : STR("false"), TG_PREC_PRIMARY);
}

static tg_expr_t constant(tg_t* g, const spv_inst_t* i) {
    wg_t* c = CTX(g);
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
        case SPV_OP_SPEC_CONSTANT_COMPOSITE:
            if (is_aggregate(c, i->type)) {
                return tg_mk(tg_name(g, i->id), TG_PREC_PRIMARY);     // module scope constant
            }
            return tg_call(g, type_str(c, i->type, false).ptr, i->ops, i->num_ops);
        default:
            // null and undef: the zero value
            return tg_fmt(g, TG_PREC_POSTFIX, "%.*s()", STR_ARG(type_str(c, i->type, false)));
    }
}

// initializer of a module scope constant
static str_t const_init(wg_t* c, uint32_t id) {
    tg_t* g = &c->g;
    const spv_inst_t* i = def(c, id);
    if (!is_aggregate(c, i->type) || (i->op != SPV_OP_CONSTANT_COMPOSITE)) {
        return (i->op == SPV_OP_CONSTANT_COMPOSITE) || !is_aggregate(c, i->type) ? tg_value(g, id).s
                                                                                : str_fmt(g->a, "%.*s()", STR_ARG(type_str(c, i->type, false)));
    }
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(type_str(c, i->type, false)));
    for (int k = 0; k < i->num_ops; k++) {
        sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(const_init(c, i->ops[k])));
    }
    sb_putc(&sb, ')');
    return sb_str(&sb);
}

// --- atomics ---

// marks the struct member or variable that an atomic pointer goes into
static void mark_atomic(wg_t* c, uint32_t ptr) {
    tg_t* g = &c->g;
    const spv_inst_t* i = def(c, ptr);
    if (i->op == SPV_OP_VARIABLE) {
        c->atomic_var[i->id] = true;
        return;
    }
    if (i->op != SPV_OP_ACCESS_CHAIN) {
        return;
    }
    uint32_t type = tg_pointee(g, tg_type(g, i->ops[0])->id)->id;
    uint32_t sid = 0;
    int member = -1;
    for (int k = 1; k < i->num_ops; k++) {
        const spv_inst_t* t = def(c, type);
        if (t->op == SPV_OP_TYPE_STRUCT) {
            uint32_t v = 0;
            tg_const_u32(g, i->ops[k], &v);
            sid = t->id;
            member = (int)v;
            type = t->ops[v];
        } else {
            type = t->ops[0];
        }
    }
    if (member >= 0) {
        if (member < 64) {
            c->atomic_member[sid] |= (uint64_t)1 << member;
        }
    } else {
        c->atomic_var[tg_root_var(g, ptr)] = true;
    }
}

static bool member_atomic(wg_t* c, uint32_t sid, int m) {
    return (m < 64) && ((c->atomic_member[sid] >> m) & 1);
}

// true when a pointer goes to an atomic value (atomicLoad and atomicStore)
static bool ptr_atomic(wg_t* c, uint32_t ptr) {
    tg_t* g = &c->g;
    const spv_inst_t* i = def(c, ptr);
    if (i->op == SPV_OP_VARIABLE) {
        return c->atomic_var[i->id] && !is_aggregate(c, tg_pointee(g, i->type)->id);
    }
    if (i->op != SPV_OP_ACCESS_CHAIN) {
        return false;
    }
    bool at = c->atomic_var[tg_root_var(g, ptr)];
    uint32_t type = tg_pointee(g, tg_type(g, i->ops[0])->id)->id;
    for (int k = 1; k < i->num_ops; k++) {
        const spv_inst_t* t = def(c, type);
        if (t->op == SPV_OP_TYPE_STRUCT) {
            uint32_t v = 0;
            tg_const_u32(g, i->ops[k], &v);
            at = member_atomic(c, t->id, (int)v);
            type = t->ops[v];
        } else {
            type = t->ops[0];
        }
    }
    return at && !is_aggregate(c, type) && (def(c, type)->op == SPV_OP_TYPE_INT);
}

// true when a type holds atomic members
static bool has_atomics(wg_t* c, uint32_t type) {
    const spv_inst_t* t = tg_strip_arrays(&c->g, type);
    if (!t || (t->op != SPV_OP_TYPE_STRUCT)) {
        return false;
    }
    for (int m = 0; m < t->num_ops; m++) {
        if (member_atomic(c, t->id, m) || has_atomics(c, t->ops[m])) {
            return true;
        }
    }
    return false;
}

static const char* atomic_name(uint16_t op) {
    switch (op) {
        case SPV_OP_ATOMIC_EXCHANGE: return "atomicExchange";
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE: return "atomicCompareExchangeWeak";
        case SPV_OP_ATOMIC_I_ADD: return "atomicAdd";
        case SPV_OP_ATOMIC_S_MIN:
        case SPV_OP_ATOMIC_U_MIN: return "atomicMin";
        case SPV_OP_ATOMIC_S_MAX:
        case SPV_OP_ATOMIC_U_MAX: return "atomicMax";
        case SPV_OP_ATOMIC_AND: return "atomicAnd";
        case SPV_OP_ATOMIC_OR: return "atomicOr";
        case SPV_OP_ATOMIC_XOR: return "atomicXor";
        default: return 0;
    }
}

static void atomic(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    if (def(c, i->ops[0])->op == SPV_OP_IMAGE_TEXEL_POINTER) {
        need(c, "image atomics", false);
        return;
    }
    str_t ptr = str_fmt(g->a, "&%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)));
    if (i->op == SPV_OP_ATOMIC_COMPARE_EXCHANGE) {
        // strong compare-exchange from the weak one; the result is the old value
        str_t cmp = tg_shared(g, i->ops[5], TG_PREC_EQ + 1);
        str_t name = tg_custom_decl(g, i, STR(""));
        tg_line(g, "for (;;) { let _r = atomicCompareExchangeWeak(%.*s, %.*s, %.*s); %.*s = _r.old_value; if (_r.exchanged || (_r.old_value != %.*s)) { break; } }",
            STR_ARG(ptr), STR_ARG(cmp), STR_ARG(arg(c, i->ops[4])), STR_ARG(name), STR_ARG(cmp));
        return;
    }
    tg_custom_decl(g, i, str_fmt(g->a, "%s(%.*s, %.*s)", atomic_name(i->op), STR_ARG(ptr), STR_ARG(arg(c, i->ops[3]))));
}

// --- expressions ---

// operand converted to the integer type 'to' when only the signedness differs
static str_t as_int(wg_t* c, uint32_t id, uint32_t to, int min_prec) {
    tg_t* g = &c->g;
    uint32_t from = def(c, id)->type;
    if ((from == to) || (tg_is_signed(g, from) == tg_is_signed(g, to)) || tg_is_float(g, from)) {
        return tg_operand(g, id, min_prec);
    }
    return str_fmt(g->a, "bitcast<%.*s>(%.*s)", STR_ARG(type_str(c, to, false)), STR_ARG(arg(c, id)));
}

// integer type with the size of type and the given signedness
static uint32_t int_type(wg_t* c, uint32_t type, bool sgn) {
    // find a matching type in the module
    tg_t* g = &c->g;
    int n = tg_vec_size(g, type);
    for (const spv_inst_t* t = g->m->sections[SPV_SEC_GLOBALS].first; t; t = t->next) {
        const spv_inst_t* s = (t->op == SPV_OP_TYPE_VECTOR) ? def(c, t->ops[0]) : t;
        if ((s->op == SPV_OP_TYPE_INT) && (s->ops[0] == 32) && ((s->ops[1] != 0) == sgn) && (tg_vec_size(g, t->id) == n) &&
            ((t->op == SPV_OP_TYPE_INT) || (t->op == SPV_OP_TYPE_VECTOR))) {
            return t->id;
        }
    }
    return type;
}

// binary operator; WGSL needs parentheses around bitwise and shift operands
static tg_expr_t binop(wg_t* c, const spv_inst_t* i, const char* op, int prec, int lmin, int rmin, uint32_t ltype, uint32_t rtype) {
    tg_t* g = &c->g;
    str_t a = ltype ? as_int(c, i->ops[0], ltype, lmin) : tg_operand(g, i->ops[0], lmin);
    str_t b = rtype ? as_int(c, i->ops[1], rtype, rmin) : tg_operand(g, i->ops[1], rmin);
    return tg_fmt(g, prec, "%.*s %s %.*s", STR_ARG(a), op, STR_ARG(b));
}

// result converted back to the result type when the operation type differs
static tg_expr_t to_result(wg_t* c, tg_expr_t e, uint32_t op_type, uint32_t result) {
    if ((op_type == result) || (tg_is_signed(&c->g, op_type) == tg_is_signed(&c->g, result))) {
        return e;
    }
    return tg_fmt(&c->g, TG_PREC_POSTFIX, "bitcast<%.*s>(%.*s)", STR_ARG(type_str(c, result, false)), STR_ARG(e.s));
}

static bool binop_expr(wg_t* c, const spv_inst_t* i, tg_expr_t* out) {
    static const struct {
        uint16_t op;
        const char* text;
        int prec;
        char kind;      // a: arithmetic, i: integer (result type), s/u: signed/unsigned operands, b: bitwise, r: relational
    } ops[] = {
        { SPV_OP_F_ADD, "+", TG_PREC_ADD, 'a' }, { SPV_OP_F_SUB, "-", TG_PREC_ADD, 'a' }, { SPV_OP_F_MUL, "*", TG_PREC_MUL, 'a' },
        { SPV_OP_F_DIV, "/", TG_PREC_MUL, 'a' }, { SPV_OP_F_REM, "%", TG_PREC_MUL, 'a' }, { SPV_OP_VECTOR_TIMES_SCALAR, "*", TG_PREC_MUL, 'a' },
        { SPV_OP_MATRIX_TIMES_SCALAR, "*", TG_PREC_MUL, 'a' }, { SPV_OP_VECTOR_TIMES_MATRIX, "*", TG_PREC_MUL, 'a' },
        { SPV_OP_MATRIX_TIMES_VECTOR, "*", TG_PREC_MUL, 'a' }, { SPV_OP_MATRIX_TIMES_MATRIX, "*", TG_PREC_MUL, 'a' },
        { SPV_OP_I_ADD, "+", TG_PREC_ADD, 'i' }, { SPV_OP_I_SUB, "-", TG_PREC_ADD, 'i' }, { SPV_OP_I_MUL, "*", TG_PREC_MUL, 'i' },
        { SPV_OP_S_DIV, "/", TG_PREC_MUL, 's' }, { SPV_OP_S_REM, "%", TG_PREC_MUL, 's' }, { SPV_OP_S_MOD, "%", TG_PREC_MUL, 's' },
        { SPV_OP_U_DIV, "/", TG_PREC_MUL, 'u' }, { SPV_OP_U_MOD, "%", TG_PREC_MUL, 'u' },
        { SPV_OP_BITWISE_OR, "|", TG_PREC_ASSIGN, 'b' }, { SPV_OP_BITWISE_XOR, "^", TG_PREC_ASSIGN, 'b' },
        { SPV_OP_BITWISE_AND, "&", TG_PREC_ASSIGN, 'b' },
        { SPV_OP_F_ORD_EQUAL, "==", TG_PREC_EQ, 'r' }, { SPV_OP_F_ORD_NOT_EQUAL, "!=", TG_PREC_EQ, 'r' },
        { SPV_OP_F_UNORD_NOT_EQUAL, "!=", TG_PREC_EQ, 'r' }, { SPV_OP_F_ORD_LESS_THAN, "<", TG_PREC_EQ, 'r' },
        { SPV_OP_F_ORD_GREATER_THAN, ">", TG_PREC_EQ, 'r' }, { SPV_OP_F_ORD_LESS_THAN_EQUAL, "<=", TG_PREC_EQ, 'r' },
        { SPV_OP_F_ORD_GREATER_THAN_EQUAL, ">=", TG_PREC_EQ, 'r' }, { SPV_OP_LOGICAL_EQUAL, "==", TG_PREC_EQ, 'r' },
        { SPV_OP_LOGICAL_NOT_EQUAL, "!=", TG_PREC_EQ, 'r' }, { SPV_OP_I_EQUAL, "==", TG_PREC_EQ, 'e' },
        { SPV_OP_I_NOT_EQUAL, "!=", TG_PREC_EQ, 'e' }, { SPV_OP_S_LESS_THAN, "<", TG_PREC_EQ, 'S' },
        { SPV_OP_S_GREATER_THAN, ">", TG_PREC_EQ, 'S' }, { SPV_OP_S_LESS_THAN_EQUAL, "<=", TG_PREC_EQ, 'S' },
        { SPV_OP_S_GREATER_THAN_EQUAL, ">=", TG_PREC_EQ, 'S' }, { SPV_OP_U_LESS_THAN, "<", TG_PREC_EQ, 'U' },
        { SPV_OP_U_GREATER_THAN, ">", TG_PREC_EQ, 'U' }, { SPV_OP_U_LESS_THAN_EQUAL, "<=", TG_PREC_EQ, 'U' },
        { SPV_OP_U_GREATER_THAN_EQUAL, ">=", TG_PREC_EQ, 'U' },
    };
    for (int k = 0; k < SKCC_COUNTOF(ops); k++) {
        if (ops[k].op != i->op) {
            continue;
        }
        int p = ops[k].prec;
        uint32_t t0 = def(c, i->ops[0])->type;
        switch (ops[k].kind) {
            case 'a': *out = binop(c, i, ops[k].text, p, p, p + 1, 0, 0); break;
            case 'i': *out = binop(c, i, ops[k].text, p, p, p + 1, i->type, i->type); break;
            case 's':
            case 'u': {
                uint32_t ot = int_type(c, i->type, ops[k].kind == 's');
                *out = to_result(c, binop(c, i, ops[k].text, p, p, p + 1, ot, ot), ot, i->type);
                break;
            }
            case 'b': *out = binop(c, i, ops[k].text, p, TG_PREC_UNARY, TG_PREC_UNARY, i->type, i->type); break;
            case 'r': *out = binop(c, i, ops[k].text, p, TG_PREC_SHIFT, TG_PREC_SHIFT, 0, 0); break;
            case 'e': *out = binop(c, i, ops[k].text, p, TG_PREC_SHIFT, TG_PREC_SHIFT, t0, t0); break;
            default: {
                uint32_t ot = int_type(c, t0, ops[k].kind == 'S');
                *out = binop(c, i, ops[k].text, p, TG_PREC_SHIFT, TG_PREC_SHIFT, ot, ot);
                break;
            }
        }
        return true;
    }
    return false;
}

// shift: the shift amount is u32; logical and arithmetic shifts by the operand type
static tg_expr_t shift(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    uint32_t t = i->type;
    bool sgn = (i->op == SPV_OP_SHIFT_RIGHT_ARITHMETIC);
    uint32_t ot = (i->op == SPV_OP_SHIFT_LEFT_LOGICAL) ? t : int_type(c, t, sgn);
    str_t a = as_int(c, i->ops[0], ot, TG_PREC_UNARY);
    uint32_t bt = def(c, i->ops[1])->type;
    uint32_t k;
    str_t b = (tg_is_signed(g, bt) && (tg_vec_size(g, bt) == 1) && tg_const_u32(g, i->ops[1], &k)) ? str_fmt(g->a, "%uu", k)
              : tg_is_signed(g, bt) ? str_fmt(g->a, "%.*s(%.*s)", STR_ARG(with_size(c, bt, "u32")), STR_ARG(arg(c, i->ops[1])))
                                    : tg_operand(g, i->ops[1], TG_PREC_UNARY);
    const char* op = (i->op == SPV_OP_SHIFT_LEFT_LOGICAL) ? "<<" : ">>";
    tg_expr_t e = tg_fmt(g, TG_PREC_SHIFT, "%.*s %s %.*s", STR_ARG(a), op, STR_ARG(b));
    return to_result(c, e, ot, t);
}

// logical and/or: '&&'/'||' for scalars, '&'/'|' for vectors; no mixing without parentheses
static tg_expr_t logical(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    bool and = i->op == SPV_OP_LOGICAL_AND;
    bool vec = tg_vec_size(g, i->type) > 1;
    const char* op = vec ? (and ? "&" : "|") : (and ? "&&" : "||");
    int prec = vec ? TG_PREC_ASSIGN : and ? TG_PREC_LAND : TG_PREC_LOR;
    tg_expr_t ea = tg_value(g, i->ops[0]);
    str_t a = (!vec && (ea.prec == prec)) ? ea.s : tg_paren(g, ea, vec ? TG_PREC_UNARY : TG_PREC_EQ);
    str_t b = tg_operand(g, i->ops[1], vec ? TG_PREC_UNARY : TG_PREC_EQ);
    return tg_fmt(g, prec, "%.*s %s %.*s", STR_ARG(a), op, STR_ARG(b));
}

static tg_expr_t outer_product(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    // column k is a * b[k]
    str_t a = tg_shared(g, i->ops[0], TG_PREC_MUL);
    str_t b = tg_shared(g, i->ops[1], TG_PREC_POSTFIX);
    int n = tg_vec_size(g, def(c, i->ops[1])->type);
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(type_str(c, i->type, false)));
    for (int k = 0; k < n; k++) {
        sb_printf(&sb, "%s%.*s * %.*s.%s", k ? ", " : "", STR_ARG(a), STR_ARG(b), tg_comp_name((uint32_t)k));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

// --- images ---

// texture and sampler expressions of a (sampled) image value
static void tex_smp(wg_t* c, uint32_t id, str_t* tex, str_t* smp) {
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

static const spv_inst_t* image_type_of(wg_t* c, uint32_t id) {
    const spv_inst_t* t = tg_type(&c->g, id);
    return (t && (t->op == SPV_OP_TYPE_SAMPLED_IMAGE)) ? def(c, t->ops[0]) : t;
}

static int coord_dims(const spv_inst_t* it) {
    return (it->ops[1] == SPV_DIM_1D) ? 1 : ((it->ops[1] == SPV_DIM_3D) || (it->ops[1] == SPV_DIM_CUBE)) ? 3 : 2;
}

static str_t swz(int n) {
    static const char* s[] = { "", "x", "xy", "xyz", "xyzw" };
    return str_from_cstr(s[n]);
}

// the first n components of a vector value
static str_t first_comps(wg_t* c, uint32_t id, int n) {
    const spv_inst_t* i = def(c, id);
    if (tg_vec_size(&c->g, i->type) == n) {
        return arg(c, id);
    }
    if (i->op == SPV_OP_CONSTANT_COMPOSITE) {
        const char* s = scalar_name(c, i->type);
        return tg_call(&c->g, (n == 1) ? s : str_fmt(c->g.a, "vec%d%c", n, s[0] == 'f' ? 'f' : s[0]).ptr, i->ops, n).s;
    }
    return str_fmt(c->g.a, "%.*s.%.*s", STR_ARG(tg_operand(&c->g, id, TG_PREC_POSTFIX)), STR_ARG(swz(n)));
}

// coordinates: "c" or "c.xy, i32(round(c.z))" for arrays (float), "c.xy, c.z" (integer);
// proj: divided by the last component, q gets the divisor
static str_t coords(wg_t* c, const spv_inst_t* it, uint32_t id, bool proj, bool integer, str_t* q) {
    tg_t* g = &c->g;
    int n = coord_dims(it);
    if (proj) {
        str_t cs = tg_shared(g, id, TG_PREC_POSTFIX);
        *q = str_fmt(g->a, "%.*s.%s", STR_ARG(cs), tg_comp_name((uint32_t)n));
        return str_fmt(g->a, "%.*s.%.*s / %.*s", STR_ARG(cs), STR_ARG(swz(n)), STR_ARG(*q));
    }
    if (it->ops[3] == 0) {
        return first_comps(c, id, n);
    }
    str_t cs = tg_shared(g, id, TG_PREC_POSTFIX);
    if (integer) {
        return str_fmt(g->a, "%.*s.%.*s, %.*s.%s", STR_ARG(cs), STR_ARG(swz(n)), STR_ARG(cs), tg_comp_name((uint32_t)n));
    }
    return str_fmt(g->a, "%.*s.%.*s, i32(round(%.*s.%s))", STR_ARG(cs), STR_ARG(swz(n)), STR_ARG(cs), tg_comp_name((uint32_t)n));
}

static tg_expr_t image_sample(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    bool dref = (i->op == SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) ||
                (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    bool proj = (i->op >= SPV_OP_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    bool explicit_lod = (i->op == SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD) ||
                        (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_EXPLICIT_LOD) || (i->op == SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD);
    tg_img_ops_t io = tg_image_ops(g, i, dref ? 3 : 2);
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    if (!tg_is_float(g, it->ops[0])) {
        need(c, "sampling integer textures", false);
    }
    str_t tex, smp, q = STR("");
    tex_smp(c, i->ops[0], &tex, &smp);
    str_t coord = coords(c, it, i->ops[1], proj, false, &q);
    strbuf_t sb;
    sb_init(&sb, g->a);
    if (dref) {
        str_t ref = arg(c, i->ops[2]);
        if (proj) {
            ref = str_fmt(g->a, "%.*s / %.*s", STR_ARG(tg_operand(g, i->ops[2], TG_PREC_MUL)), STR_ARG(q));
        }
        const char* fn = (explicit_lod || io.lod) ? "textureSampleCompareLevel" : "textureSampleCompare";
        sb_printf(&sb, "%s(%.*s, %.*s, %.*s, %.*s", fn, STR_ARG(tex), STR_ARG(smp), STR_ARG(coord), STR_ARG(ref));
    } else {
        const char* fn = io.lod ? "textureSampleLevel" : io.dx ? "textureSampleGrad" : io.bias ? "textureSampleBias" : "textureSample";
        sb_printf(&sb, "%s(%.*s, %.*s, %.*s", fn, STR_ARG(tex), STR_ARG(smp), STR_ARG(coord));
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

static tg_expr_t image_query(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    const spv_inst_t* it = image_type_of(c, i->ops[0]);
    str_t tex, smp;
    tex_smp(c, i->ops[0], &tex, &smp);
    if (i->op == SPV_OP_IMAGE_QUERY_LEVELS) {
        return tg_fmt(g, TG_PREC_POSTFIX, "i32(textureNumLevels(%.*s))", STR_ARG(tex));
    }
    if (i->op == SPV_OP_IMAGE_QUERY_SAMPLES) {
        return tg_fmt(g, TG_PREC_POSTFIX, "i32(textureNumSamples(%.*s))", STR_ARG(tex));
    }
    str_t lod = (i->op == SPV_OP_IMAGE_QUERY_SIZE_LOD) ? str_fmt(g->a, ", %.*s", STR_ARG(arg(c, i->ops[1]))) : STR("");
    int n = (it->ops[1] == SPV_DIM_CUBE) ? 2 : coord_dims(it);
    str_t dims = str_fmt(g->a, "textureDimensions(%.*s%.*s)", STR_ARG(tex), STR_ARG(lod));
    str_t dt = (n == 1) ? STR("i32") : str_fmt(g->a, "vec%di", n);
    if (it->ops[3] == 0) {
        return tg_fmt(g, TG_PREC_POSTFIX, "%.*s(%.*s)", STR_ARG(dt), STR_ARG(dims));
    }
    return tg_fmt(g, TG_PREC_POSTFIX, "vec%di(%.*s(%.*s), i32(textureNumLayers(%.*s)))", n + 1, STR_ARG(dt), STR_ARG(dims), STR_ARG(tex));
}

static tg_expr_t image_op(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    str_t tex, smp, q;
    switch (i->op) {
        case SPV_OP_IMAGE_FETCH: {
            tg_img_ops_t io = tg_image_ops(g, i, 2);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            tex_smp(c, i->ops[0], &tex, &smp);
            str_t coord = coords(c, it, i->ops[1], false, true, &q);
            if (io.offset) {
                if (it->ops[3] != 0) {
                    need(c, "texelFetchOffset on array textures", false);
                }
                coord = str_fmt(g->a, "%.*s + %.*s", STR_ARG(tg_operand(g, i->ops[1], TG_PREC_ADD)), STR_ARG(tg_operand(g, io.offset, TG_PREC_ADD + 1)));
            }
            str_t last = io.sample ? arg(c, io.sample) : io.lod ? arg(c, io.lod) : STR("0i");
            return tg_fmt(g, TG_PREC_POSTFIX, "textureLoad(%.*s, %.*s, %.*s)", STR_ARG(tex), STR_ARG(coord), STR_ARG(last));
        }
        case SPV_OP_IMAGE_READ: {
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            return tg_fmt(g, TG_PREC_POSTFIX, "textureLoad(%.*s, %.*s)", STR_ARG(arg(c, i->ops[0])), STR_ARG(coords(c, it, i->ops[1], false, true, &q)));
        }
        case SPV_OP_IMAGE_GATHER:
        case SPV_OP_IMAGE_DREF_GATHER: {
            tg_img_ops_t io = tg_image_ops(g, i, 3);
            tex_smp(c, i->ops[0], &tex, &smp);
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            str_t coord = coords(c, it, i->ops[1], false, false, &q);
            strbuf_t sb;
            sb_init(&sb, g->a);
            if (i->op == SPV_OP_IMAGE_DREF_GATHER) {
                sb_printf(&sb, "textureGatherCompare(%.*s, %.*s, %.*s, %.*s", STR_ARG(tex), STR_ARG(smp), STR_ARG(coord), STR_ARG(arg(c, i->ops[2])));
            } else {
                uint32_t comp = 0;
                tg_const_u32(g, i->ops[2], &comp);
                sb_printf(&sb, "textureGather(%ui, %.*s, %.*s, %.*s", comp & 3, STR_ARG(tex), STR_ARG(smp), STR_ARG(coord));
            }
            if (io.offset) {
                sb_printf(&sb, ", %.*s", STR_ARG(arg(c, io.offset)));
            }
            sb_putc(&sb, ')');
            return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
        }
        case SPV_OP_IMAGE_QUERY_LOD:
            need(c, "textureQueryLod", false);
            return tg_mk(STR("vec2f()"), TG_PREC_POSTFIX);
        case SPV_OP_IMAGE_QUERY_SIZE_LOD:
        case SPV_OP_IMAGE_QUERY_SIZE:
        case SPV_OP_IMAGE_QUERY_LEVELS:
        case SPV_OP_IMAGE_QUERY_SAMPLES:
            return image_query(c, i);
        default:
            return image_sample(c, i);
    }
}

// --- GLSL.std.450 ---

typedef struct {
    uint16_t op;
    const char* name;
} ext_func_t;

static tg_expr_t ext_inst(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    static const ext_func_t funcs[] = {
        { SPV_GLSL_ROUND, "round" }, { SPV_GLSL_ROUND_EVEN, "round" }, { SPV_GLSL_TRUNC, "trunc" }, { SPV_GLSL_F_ABS, "abs" },
        { SPV_GLSL_S_ABS, "abs" }, { SPV_GLSL_F_SIGN, "sign" }, { SPV_GLSL_S_SIGN, "sign" }, { SPV_GLSL_FLOOR, "floor" },
        { SPV_GLSL_CEIL, "ceil" }, { SPV_GLSL_FRACT, "fract" }, { SPV_GLSL_RADIANS, "radians" }, { SPV_GLSL_DEGREES, "degrees" },
        { SPV_GLSL_SIN, "sin" }, { SPV_GLSL_COS, "cos" }, { SPV_GLSL_TAN, "tan" }, { SPV_GLSL_ASIN, "asin" },
        { SPV_GLSL_ACOS, "acos" }, { SPV_GLSL_ATAN, "atan" }, { SPV_GLSL_SINH, "sinh" }, { SPV_GLSL_COSH, "cosh" },
        { SPV_GLSL_TANH, "tanh" }, { SPV_GLSL_ASINH, "asinh" }, { SPV_GLSL_ACOSH, "acosh" }, { SPV_GLSL_ATANH, "atanh" },
        { SPV_GLSL_ATAN2, "atan2" }, { SPV_GLSL_POW, "pow" }, { SPV_GLSL_EXP, "exp" }, { SPV_GLSL_LOG, "log" },
        { SPV_GLSL_EXP2, "exp2" }, { SPV_GLSL_LOG2, "log2" }, { SPV_GLSL_SQRT, "sqrt" }, { SPV_GLSL_INVERSE_SQRT, "inverseSqrt" },
        { SPV_GLSL_DETERMINANT, "determinant" }, { SPV_GLSL_F_MIN, "min" }, { SPV_GLSL_U_MIN, "min" }, { SPV_GLSL_S_MIN, "min" },
        { SPV_GLSL_F_MAX, "max" }, { SPV_GLSL_U_MAX, "max" }, { SPV_GLSL_S_MAX, "max" }, { SPV_GLSL_F_CLAMP, "clamp" },
        { SPV_GLSL_U_CLAMP, "clamp" }, { SPV_GLSL_S_CLAMP, "clamp" }, { SPV_GLSL_F_MIX, "mix" }, { SPV_GLSL_STEP, "step" },
        { SPV_GLSL_SMOOTH_STEP, "smoothstep" }, { SPV_GLSL_FMA, "fma" }, { SPV_GLSL_LDEXP, "ldexp" }, { SPV_GLSL_LENGTH, "length" },
        { SPV_GLSL_DISTANCE, "distance" }, { SPV_GLSL_CROSS, "cross" }, { SPV_GLSL_NORMALIZE, "normalize" },
        { SPV_GLSL_FACE_FORWARD, "faceForward" }, { SPV_GLSL_REFLECT, "reflect" }, { SPV_GLSL_REFRACT, "refract" },
        { SPV_GLSL_PACK_UNORM_4X8, "pack4x8unorm" }, { SPV_GLSL_PACK_SNORM_4X8, "pack4x8snorm" },
        { SPV_GLSL_PACK_UNORM_2X16, "pack2x16unorm" }, { SPV_GLSL_PACK_SNORM_2X16, "pack2x16snorm" },
        { SPV_GLSL_PACK_HALF_2X16, "pack2x16float" }, { SPV_GLSL_UNPACK_UNORM_4X8, "unpack4x8unorm" },
        { SPV_GLSL_UNPACK_SNORM_4X8, "unpack4x8snorm" }, { SPV_GLSL_UNPACK_UNORM_2X16, "unpack2x16unorm" },
        { SPV_GLSL_UNPACK_SNORM_2X16, "unpack2x16snorm" }, { SPV_GLSL_UNPACK_HALF_2X16, "unpack2x16float" },
        { SPV_GLSL_FIND_I_LSB, "firstTrailingBit" }, { SPV_GLSL_FIND_S_MSB, "firstLeadingBit" }, { SPV_GLSL_FIND_U_MSB, "firstLeadingBit" },
    };
    uint32_t op = i->ops[1];
    for (int k = 0; k < SKCC_COUNTOF(funcs); k++) {
        if (funcs[k].op == op) {
            tg_expr_t e = tg_call(g, funcs[k].name, &i->ops[2], i->num_ops - 2);
            uint32_t at = def(c, i->ops[2])->type;
            if (!tg_is_float(g, i->type) && !tg_is_float(g, at) && (tg_is_signed(g, at) != tg_is_signed(g, i->type))) {
                return to_result(c, e, at, i->type);     // findLSB/findMSB of uint give int
            }
            return e;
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

// isnan, isinf: bit tests (no WGSL functions)
static tg_expr_t float_class(wg_t* c, const spv_inst_t* i) {
    tg_t* g = &c->g;
    uint32_t t = def(c, i->ops[0])->type;
    str_t ut = with_size(c, t, "u32");
    str_t bits = str_fmt(g->a, "(bitcast<%.*s>(%.*s) & %.*s)", STR_ARG(ut), STR_ARG(arg(c, i->ops[0])), STR_ARG(splat(c, t, "u32", "0x7fffffffu")));
    const char* op = (i->op == SPV_OP_IS_NAN) ? ">" : "==";
    return tg_fmt(g, TG_PREC_EQ, "%.*s %s %.*s", STR_ARG(bits), op, STR_ARG(splat(c, t, "u32", "0x7f800000u")));
}

static tg_expr_t expr(tg_t* g, const spv_inst_t* i) {
    wg_t* c = CTX(g);
    tg_expr_t e;
    if (binop_expr(c, i, &e)) {
        return e;
    }
    switch (i->op) {
        case SPV_OP_LOAD:
            if (ptr_atomic(c, i->ops[0])) {
                return tg_fmt(g, TG_PREC_POSTFIX, "atomicLoad(&%.*s)", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)));
            }
            need(c, "copying values with atomic members", !has_atomics(c, i->type));
            return tg_value(g, i->ops[0]);
        case SPV_OP_SAMPLED_IMAGE:
        case SPV_OP_IMAGE:
            return tg_value(g, i->ops[0]);
        case SPV_OP_BITCAST:
            return tg_fmt(g, TG_PREC_POSTFIX, "bitcast<%.*s>(%.*s)", STR_ARG(type_str(c, i->type, false)), STR_ARG(arg(c, i->ops[0])));
        case SPV_OP_LOGICAL_AND:
        case SPV_OP_LOGICAL_OR:
            return logical(c, i);
        case SPV_OP_SHIFT_LEFT_LOGICAL:
        case SPV_OP_SHIFT_RIGHT_LOGICAL:
        case SPV_OP_SHIFT_RIGHT_ARITHMETIC:
            return shift(c, i);
        case SPV_OP_F_NEGATE:
        case SPV_OP_S_NEGATE:
            if ((i->op == SPV_OP_S_NEGATE) && !tg_is_signed(g, i->type)) {
                return tg_fmt(g, TG_PREC_ADD, "%.*s - %.*s", STR_ARG(splat(c, i->type, "u32", "0u")), STR_ARG(tg_operand(g, i->ops[0], TG_PREC_MUL)));
            }
            return tg_fmt(g, TG_PREC_UNARY, "-%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)));
        case SPV_OP_NOT:
            return tg_fmt(g, TG_PREC_UNARY, "~%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)));
        case SPV_OP_LOGICAL_NOT:
            return tg_fmt(g, TG_PREC_UNARY, "!%.*s", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)));
        case SPV_OP_IS_NAN:
        case SPV_OP_IS_INF:
            return float_class(c, i);
        case SPV_OP_F_MOD: {
            // GLSL mod(): a - b * floor(a / b)
            str_t a = tg_shared(g, i->ops[0], TG_PREC_MUL);
            str_t b = tg_shared(g, i->ops[1], TG_PREC_MUL + 1);
            return tg_fmt(g, TG_PREC_ADD, "%.*s - %.*s * floor(%.*s / %.*s)", STR_ARG(a), STR_ARG(b), STR_ARG(a), STR_ARG(b));
        }
        case SPV_OP_OUTER_PRODUCT:
            return outer_product(c, i);
        case SPV_OP_SELECT:
            return tg_call3(g, "select", i->ops[2], i->ops[1], i->ops[0]);
        case SPV_OP_BIT_REVERSE:
            return tg_call1(g, "reverseBits", i->ops[0]);
        case SPV_OP_BIT_COUNT: {
            tg_expr_t r = tg_call1(g, "countOneBits", i->ops[0]);
            return to_result(c, r, def(c, i->ops[0])->type, i->type);
        }
        case SPV_OP_BIT_FIELD_INSERT:
            return tg_fmt(g, TG_PREC_POSTFIX, "insertBits(%.*s, %.*s, u32(%.*s), u32(%.*s))", STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])),
                STR_ARG(arg(c, i->ops[2])), STR_ARG(arg(c, i->ops[3])));
        case SPV_OP_BIT_FIELD_S_EXTRACT:
        case SPV_OP_BIT_FIELD_U_EXTRACT:
            return tg_fmt(g, TG_PREC_POSTFIX, "extractBits(%.*s, u32(%.*s), u32(%.*s))", STR_ARG(arg(c, i->ops[0])), STR_ARG(arg(c, i->ops[1])),
                STR_ARG(arg(c, i->ops[2])));
        case SPV_OP_DPDX: return tg_call1(g, "dpdx", i->ops[0]);
        case SPV_OP_DPDY: return tg_call1(g, "dpdy", i->ops[0]);
        case SPV_OP_DPDX_FINE: return tg_call1(g, "dpdxFine", i->ops[0]);
        case SPV_OP_DPDY_FINE: return tg_call1(g, "dpdyFine", i->ops[0]);
        case SPV_OP_DPDX_COARSE: return tg_call1(g, "dpdxCoarse", i->ops[0]);
        case SPV_OP_DPDY_COARSE: return tg_call1(g, "dpdyCoarse", i->ops[0]);
        case SPV_OP_FWIDTH: return tg_call1(g, "fwidth", i->ops[0]);
        case SPV_OP_FWIDTH_FINE: return tg_call1(g, "fwidthFine", i->ops[0]);
        case SPV_OP_FWIDTH_COARSE: return tg_call1(g, "fwidthCoarse", i->ops[0]);
        case SPV_OP_EXT_INST:
            return ext_inst(c, i);
        case SPV_OP_IMAGE_TEXEL_POINTER:
            return tg_mk(STR("INVALID"), TG_PREC_PRIMARY);
        case SPV_OP_ARRAY_LENGTH:
            return tg_fmt(g, TG_PREC_POSTFIX, "arrayLength(&%.*s.%.*s)", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)),
                STR_ARG(tg_member_name(g, tg_pointee(g, tg_type(g, i->ops[0])->id)->id, (int)i->ops[1])));
        default:
            break;
    }
    if (tg_common_expr(g, i, &e)) {
        return e;
    }
    if ((i->op >= SPV_OP_IMAGE_SAMPLE_IMPLICIT_LOD) && (i->op <= SPV_OP_IMAGE_QUERY_SAMPLES)) {
        return image_op(c, i);
    }
    tg_error(g, "internal error: %s in WGSL output", spv_op_name(i->op));
    return tg_mk(STR("0"), TG_PREC_PRIMARY);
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
        case SPV_OP_SELECT:
            return is_aggregate(CTX(g), i->type) ? TG_CUSTOM : -1;
        case SPV_OP_EXT_INST:
            return ((i->ops[1] == SPV_GLSL_MODF_STRUCT) || (i->ops[1] == SPV_GLSL_FREXP_STRUCT)) ? TG_CUSTOM : -1;
        default:
            return atomic_name(i->op) ? TG_CUSTOM : -1;
    }
}

static void barrier(wg_t* c, uint32_t sem_id) {
    uint32_t sem = 0;
    tg_const_u32(&c->g, sem_id, &sem);
    need(c, "barriers outside compute shaders", c->stage == STAGE_CS);
    if (sem & SPV_SEM_UNIFORM_MEMORY) {
        tg_line(&c->g, "storageBarrier();");
    }
    if (sem & SPV_SEM_IMAGE_MEMORY) {
        tg_line(&c->g, "textureBarrier();");
    }
    if ((sem & SPV_SEM_WORKGROUP_MEMORY) || !(sem & (SPV_SEM_UNIFORM_MEMORY | SPV_SEM_IMAGE_MEMORY))) {
        tg_line(&c->g, "workgroupBarrier();");
    }
}

static void stmt(tg_t* g, const spv_inst_t* i) {
    wg_t* c = CTX(g);
    switch (i->op) {
        case SPV_OP_STORE: {
            if (tg_builtin(g, tg_root_var(g, i->ops[0])) == SPV_BUILTIN_POINT_SIZE) {
                return;     // no point size in WebGPU
            }
            str_t p = tg_value(g, i->ops[0]).s;
            if (ptr_atomic(c, i->ops[0])) {
                tg_line(g, "atomicStore(&%.*s, %.*s);", STR_ARG(p), STR_ARG(arg(c, i->ops[1])));
                return;
            }
            need(c, "copying values with atomic members", !has_atomics(c, def(c, i->ops[1])->type));
            tg_line(g, "%.*s = %.*s;", STR_ARG(p), STR_ARG(arg(c, i->ops[1])));
            return;
        }
        case SPV_OP_IMAGE_WRITE: {
            str_t q;
            const spv_inst_t* it = image_type_of(c, i->ops[0]);
            tg_line(g, "textureStore(%.*s, %.*s, %.*s);", STR_ARG(arg(c, i->ops[0])), STR_ARG(coords(c, it, i->ops[1], false, true, &q)), STR_ARG(arg(c, i->ops[2])));
            return;
        }
        case SPV_OP_CONTROL_BARRIER:
            barrier(c, i->ops[2]);
            return;
        case SPV_OP_MEMORY_BARRIER:
            barrier(c, i->ops[1]);
            return;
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
        case SPV_OP_SELECT: {
            str_t name = tg_custom_decl(g, i, STR(""));
            tg_line(g, "if (%.*s) { %.*s = %.*s; } else { %.*s = %.*s; }", STR_ARG(arg(c, i->ops[0])), STR_ARG(name), STR_ARG(arg(c, i->ops[1])), STR_ARG(name),
                STR_ARG(arg(c, i->ops[2])));
            return;
        }
        case SPV_OP_EXT_INST: {
            str_t n = tg_custom_decl(g, i, STR(""));
            bool modf = i->ops[1] == SPV_GLSL_MODF_STRUCT;
            tg_line(g, "{ let _r = %s(%.*s); %.*s._m0 = _r.fract; %.*s._m1 = _r.%s; }", modf ? "modf" : "frexp", STR_ARG(arg(c, i->ops[2])), STR_ARG(n), STR_ARG(n),
                modf ? "whole" : "exp");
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
    wg_t* c = CTX(g);
    if (c->mask_out.len > 0) {
        tg_line(g, "stage_out.%.*s = u32(%.*s[0]);", STR_ARG(c->mask_out), STR_ARG(c->mask_out));
    }
}

static void prologue(tg_t* g) {
    wg_t* c = CTX(g);
    if (c->has_out) {
        tg_line(g, "var stage_out : skcc_out;");
    }
    if (c->mask_in.len > 0) {
        tg_line(g, "var %.*s = array<i32, 1>(bitcast<i32>(stage_in.%.*s));", STR_ARG(c->mask_in), STR_ARG(c->mask_in));
    }
    if (c->mask_out.len > 0) {
        tg_line(g, "var %.*s = array<i32, 1>(-1i);", STR_ARG(c->mask_out));
    }
}

static bool reserved(str_t s) {
    static const char* words[] = {
        // keywords
        "alias", "break", "case", "const", "const_assert", "continue", "continuing", "default", "diagnostic", "discard", "else",
        "enable", "false", "fn", "for", "if", "let", "loop", "override", "requires", "return", "struct", "switch", "true", "var",
        "while",
        // reserved words
        "NULL", "Self", "abstract", "active", "alignas", "alignof", "as", "asm", "asm_fragment", "async", "attribute", "auto",
        "await", "become", "binding_array", "cast", "catch", "class", "co_await", "co_return", "co_yield", "coherent",
        "column_major", "common", "compile", "compile_fragment", "concept", "const_cast", "consteval", "constexpr", "constinit",
        "crate", "debugger", "decltype", "delete", "demote", "demote_to_helper", "do", "dynamic_cast", "enum", "explicit",
        "export", "extends", "extern", "external", "fallthrough", "filter", "final", "finally", "friend", "from", "fxgroup", "get",
        "goto", "groupshared", "highp", "impl", "implements", "import", "inline", "instanceof", "interface", "layout", "lowp",
        "macro", "macro_rules", "match", "mediump", "meta", "mod", "module", "move", "mut", "mutable", "namespace", "new", "nil",
        "noexcept", "noinline", "nointerpolation", "non_coherent", "noncoherent", "noperspective", "null", "nullptr", "of",
        "operator", "package", "packoffset", "partition", "pass", "patch", "pixelfragment", "precise", "precision", "premerge",
        "priv", "protected", "pub", "public", "readonly", "ref", "regardless", "register", "reinterpret_cast", "require",
        "resource", "restrict", "self", "set", "shared", "sizeof", "smooth", "snorm", "static", "static_assert", "static_cast",
        "std", "subroutine", "super", "target", "template", "this", "thread_local", "throw", "trait", "try", "type", "typedef",
        "typeid", "typename", "typeof", "union", "unless", "unorm", "unsafe", "unsized", "use", "using", "varying", "virtual",
        "volatile", "wgsl", "where", "with", "writeonly", "yield",
        // predeclared types and functions used in the output
        "bool", "f16", "f32", "i32", "u32", "vec2", "vec3", "vec4", "mat2x2", "mat3x3", "mat4x4", "array", "atomic", "sampler",
        "sampler_comparison", "texture_2d", "texture_3d", "texture_cube", "texture_2d_array", "texture_multisampled_2d",
        "texture_depth_2d", "texture_depth_cube", "texture_depth_2d_array", "texture_depth_multisampled_2d", "ptr",
        "bitcast", "select", "abs", "sign", "round", "trunc", "floor", "ceil", "fract", "radians", "degrees", "sin", "cos", "tan",
        "asin", "acos", "atan", "sinh", "cosh", "tanh", "asinh", "acosh", "atanh", "atan2", "pow", "exp", "log", "exp2", "log2",
        "sqrt", "inverseSqrt", "determinant", "transpose", "min", "max", "clamp", "mix", "step", "smoothstep", "fma", "ldexp",
        "frexp", "modf", "length", "distance", "cross", "dot", "normalize", "faceForward", "reflect", "refract", "any", "all",
        "dpdx", "dpdy", "dpdxFine", "dpdyFine", "dpdxCoarse", "dpdyCoarse", "fwidth", "fwidthFine", "fwidthCoarse",
        "countOneBits", "reverseBits", "extractBits", "insertBits", "firstLeadingBit", "firstTrailingBit", "arrayLength",
        "textureSample", "textureSampleBias", "textureSampleLevel", "textureSampleGrad", "textureSampleCompare",
        "textureSampleCompareLevel", "textureLoad", "textureStore", "textureGather", "textureGatherCompare",
        "textureDimensions", "textureNumLevels", "textureNumLayers", "textureNumSamples", "workgroupBarrier", "storageBarrier",
        "textureBarrier", "atomicLoad", "atomicStore", "atomicAdd", "atomicMin", "atomicMax", "atomicAnd", "atomicOr",
        "atomicXor", "atomicExchange", "atomicCompareExchangeWeak", "main", "stage_in", "stage_out", "skcc_in", "skcc_out",
    };
    for (int i = 0; i < SKCC_COUNTOF(words); i++) {
        if (str_eq_cstr(s, words[i])) {
            return true;
        }
    }
    if ((s.len >= 2) && (s.ptr[0] == '_') && (s.ptr[1] == '_')) {
        return true;
    }
    if ((s.len > 4) && ((memcmp(s.ptr, "vec", 3) == 0) || (memcmp(s.ptr, "mat", 3) == 0)) && (s.ptr[3] >= '2') && (s.ptr[3] <= '4')) {
        return true;    // vec4f, mat3x3f, ...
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

static lay_t struct_layout(wg_t* c, uint32_t sid, strbuf_t* sb);

// WGSL size and alignment of a type
static lay_t natural(wg_t* c, uint32_t type) {
    const spv_inst_t* t = def(c, type);
    switch (t->op) {
        case SPV_OP_TYPE_VECTOR: {
            int n = (int)t->ops[1];
            return (lay_t){ 4 * n, (n == 2) ? 8 : 16 };
        }
        case SPV_OP_TYPE_MATRIX: {
            lay_t col = natural(c, t->ops[0]);
            return (lay_t){ align_up(col.size, col.align) * (int)t->ops[1], col.align };
        }
        case SPV_OP_TYPE_ARRAY:
        case SPV_OP_TYPE_RUNTIME_ARRAY: {
            uint32_t n = 1;
            if (t->op == SPV_OP_TYPE_ARRAY) {
                tg_const_u32(&c->g, t->ops[1], &n);
            }
            lay_t e = natural(c, t->ops[0]);
            return (lay_t){ align_up(e.size, e.align) * (int)n, e.align };
        }
        case SPV_OP_TYPE_STRUCT: return struct_layout(c, type, 0);
        default: return (lay_t){ 4, 4 };
    }
}

// checks the array and matrix strides of a buffer member against the WGSL layout
static void check_strides(wg_t* c, uint32_t sid, int m) {
    tg_t* g = &c->g;
    for (const spv_inst_t* t = def(c, def(c, sid)->ops[m]); t; t = def(c, t->ops[0])) {
        if ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY)) {
            uint32_t stride = 0;
            lay_t e = natural(c, t->ops[0]);
            if (tg_deco(g, t->id, SPV_DECO_ARRAY_STRIDE, &stride) && ((int)stride != align_up(e.size, e.align))) {
                need(c, "this array stride in a buffer", false);
            }
            continue;
        }
        if (t->op == SPV_OP_TYPE_MATRIX) {
            uint32_t ms = 0;
            lay_t col = natural(c, t->ops[0]);
            if (tg_member_deco(g, sid, m, SPV_DECO_ROW_MAJOR, 0)) {
                need(c, "row_major matrices", false);
            }
            if (tg_member_deco(g, sid, m, SPV_DECO_MATRIX_STRIDE, &ms) && ((int)ms != align_up(col.size, col.align))) {
                need(c, "this matrix stride in a buffer", false);
            }
        }
        break;
    }
}

// size of a struct; writes the members to sb (when not NULL). Members of
// structs with Offset decorations (buffer layouts) get @size for the gaps.
static lay_t struct_layout(wg_t* c, uint32_t sid, strbuf_t* sb) {
    tg_t* g = &c->g;
    const spv_inst_t* t = def(c, sid);
    bool layout = (t->num_ops > 0) && tg_member_deco(g, sid, 0, SPV_DECO_OFFSET, 0);
    int n = t->num_ops;
    int* offs = arena_alloc(g->a, sizeof(int) * (size_t)(n + 1));
    int* sizes = arena_alloc(g->a, sizeof(int) * (size_t)(n + 1));
    int cur = 0, align = 1;
    for (int m = 0; m < n; m++) {
        lay_t l = natural(c, t->ops[m]);
        int start = align_up(cur, l.align);
        if (layout) {
            uint32_t off = 0;
            tg_member_deco(g, sid, m, SPV_DECO_OFFSET, &off);
            if (start > (int)off) {
                need(c, "this buffer layout", false);
            }
            start = (int)off;
        }
        offs[m] = start;
        sizes[m] = l.size;
        cur = start + l.size;
        align = (l.align > align) ? l.align : align;
    }
    int size = align_up(cur, align);
    // arrays of this struct with a larger stride: the last member gets larger
    for (const spv_inst_t* a = g->m->sections[SPV_SEC_GLOBALS].first; layout && a; a = a->next) {
        uint32_t stride = 0;
        if (((a->op == SPV_OP_TYPE_ARRAY) || (a->op == SPV_OP_TYPE_RUNTIME_ARRAY)) && (a->ops[0] == sid) && tg_deco(g, a->id, SPV_DECO_ARRAY_STRIDE, &stride) &&
            ((int)stride > size)) {
            size = (int)stride;
        }
    }
    offs[n] = size;
    if (sb) {
        for (int m = 0; m < n; m++) {
            if (layout) {
                check_strides(c, sid, m);
            }
            int room = offs[m + 1] - offs[m];
            bool last_pad = (m + 1 == n) && (align_up(offs[m] + sizes[m], align) < size);
            str_t attr = (layout && ((room > sizes[m] && (m + 1 < n) && (offs[m + 1] > align_up(offs[m] + sizes[m], natural(c, t->ops[m + 1]).align))) || last_pad))
                             ? str_fmt(g->a, "@size(%d) ", room)
                             : STR("");
            sb_printf(sb, "    %.*s%.*s : %.*s,\n", STR_ARG(attr), STR_ARG(tg_member_name(g, sid, m)), STR_ARG(type_str(c, t->ops[m], member_atomic(c, sid, m))));
        }
    }
    return (lay_t){ size, align };
}

// --- module level ---

typedef struct {
    int builtin;
    const char* name;
    bool to_int;        // the WGSL value is u32, the SPIR-V variable i32
} bi_t;

static const bi_t* builtin_info(int b) {
    static const bi_t bis[] = {
        { SPV_BUILTIN_POSITION, "position", false }, { SPV_BUILTIN_FRAG_COORD, "position", false },
        { SPV_BUILTIN_FRAG_DEPTH, "frag_depth", false }, { SPV_BUILTIN_VERTEX_INDEX, "vertex_index", true },
        { SPV_BUILTIN_INSTANCE_INDEX, "instance_index", true }, { SPV_BUILTIN_FRONT_FACING, "front_facing", false },
        { SPV_BUILTIN_SAMPLE_ID, "sample_index", true }, { SPV_BUILTIN_GLOBAL_INVOCATION_ID, "global_invocation_id", false },
        { SPV_BUILTIN_LOCAL_INVOCATION_ID, "local_invocation_id", false }, { SPV_BUILTIN_WORKGROUP_ID, "workgroup_id", false },
        { SPV_BUILTIN_LOCAL_INVOCATION_INDEX, "local_invocation_index", false },
        { SPV_BUILTIN_NUM_WORKGROUPS, "num_workgroups", false },
    };
    for (int i = 0; i < SKCC_COUNTOF(bis); i++) {
        if (bis[i].builtin == b) {
            return &bis[i];
        }
    }
    return 0;
}

// interpolation attribute of a user varying (vertex outputs and fragment inputs)
static const char* interp_attr(wg_t* c, uint32_t id, uint32_t type) {
    tg_t* g = &c->g;
    if (tg_deco(g, id, SPV_DECO_FLAT, 0) || !tg_is_float(g, type)) {
        return " @interpolate(flat)";
    }
    bool np = tg_deco(g, id, SPV_DECO_NO_PERSPECTIVE, 0);
    if (tg_deco(g, id, SPV_DECO_CENTROID, 0)) {
        return np ? " @interpolate(linear, centroid)" : " @interpolate(perspective, centroid)";
    }
    if (tg_deco(g, id, SPV_DECO_SAMPLE, 0)) {
        return np ? " @interpolate(linear, sample)" : " @interpolate(perspective, sample)";
    }
    return np ? " @interpolate(linear)" : "";
}

// the stage input or output struct, members ordered by location, built-ins last
static bool io_struct(wg_t* c, bool in) {
    tg_t* g = &c->g;
    int num = 0;
    const char* var = in ? "stage_in" : "stage_out";
    bool has_pos = false;
    strbuf_t body;
    sb_init(&body, g->a);
    // dual-source blending: an output with Index 1; then both location 0
    // outputs need @blend_src (Index is optional for index 0)
    if (!in && (c->stage == STAGE_FS)) {
        for (int k = 0; k < g->num_iface; k++) {
            uint32_t index = 0;
            if ((def(c, g->iface[k])->ops[0] == SPV_SC_OUTPUT) && tg_deco(g, g->iface[k], SPV_DECO_INDEX, &index) && (index == 1)) {
                c->dual_source = true;
            }
        }
    }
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
                    if (b == SPV_BUILTIN_POINT_SIZE) {
                        tg_fix_name(g, v->id, STR("INVALID"));
                        continue;
                    }
                    if (b == SPV_BUILTIN_SAMPLE_MASK) {
                        // i32[1] in GLSL: a local array, copied in the prologue or before return
                        tg_fix_name(g, v->id, bn);
                        *(in ? &c->mask_in : &c->mask_out) = bn;
                        sb_printf(&body, "    @builtin(sample_mask) %.*s : u32,\n", STR_ARG(bn));
                        num++;
                        continue;
                    }
                    const bi_t* bi = builtin_info(b);
                    if (!bi) {
                        need(c, str_fmt(g->a, "built-in variable %.*s", STR_ARG(bn)).ptr, false);
                        continue;
                    }
                    str_t member = str_from_cstr((b == SPV_BUILTIN_POSITION) ? "gl_Position" : (b == SPV_BUILTIN_FRAG_COORD) ? "gl_FragCoord" : bn.ptr);
                    str_t ref = str_fmt(g->a, "%s.%.*s", var, STR_ARG(member));
                    tg_fix_name(g, v->id, bi->to_int ? str_fmt(g->a, "i32(%.*s)", STR_ARG(ref)) : ref);
                    has_pos |= (b == SPV_BUILTIN_POSITION);
                    sb_printf(&body, "    @builtin(%s) %.*s : %.*s,\n", bi->name, STR_ARG(member), STR_ARG(bi->to_int ? STR("u32") : type_str(c, type, false)));
                    num++;
                    continue;
                }
                if (def(c, type)->op == SPV_OP_TYPE_STRUCT) {
                    need(c, "interface blocks", false);
                    continue;
                }
                str_t member = tg_unique(g, tg_opname(g, v->id), v->id);
                tg_fix_name(g, v->id, str_fmt(g->a, "%s.%.*s", var, STR_ARG(member)));
                bool varying = (in && (c->stage == STAGE_FS)) || (!in && (c->stage == STAGE_VS));
                const char* interp = varying ? interp_attr(c, v->id, type) : "";
                uint32_t index = 0;
                char blend[32] = "";
                if (!in && c->dual_source && (l == 0)) {
                    tg_deco(g, v->id, SPV_DECO_INDEX, &index);
                    snprintf(blend, sizeof(blend), " @blend_src(%u)", index);
                }
                sb_printf(&body, "    @location(%u)%s%s %.*s : %.*s,\n", l, blend, interp, STR_ARG(member), STR_ARG(type_str(c, type, false)));
                num++;
            }
        }
    }
    if (!in && (c->stage == STAGE_VS) && !has_pos) {
        // WGSL vertex shaders must return a position
        sb_puts(&body, "    @builtin(position) gl_Position : vec4f,\n");
        num++;
    }
    if (num > 0) {
        tg_line(g, "struct skcc_%s {", in ? "in" : "out");
        sb_put(g->out, sb_str(&body));
        tg_line(g, "}");
        tg_line(g, "");
    }
    return num > 0;
}

static const char* storage_format(uint32_t format) {
    static const struct {
        const char* glsl;
        const char* wgsl;
    } formats[] = {
        { "rgba8", "rgba8unorm" }, { "rgba8_snorm", "rgba8snorm" }, { "rgba8ui", "rgba8uint" }, { "rgba8i", "rgba8sint" },
        { "rgba16ui", "rgba16uint" }, { "rgba16i", "rgba16sint" }, { "rgba16f", "rgba16float" }, { "r32ui", "r32uint" },
        { "r32i", "r32sint" }, { "r32f", "r32float" }, { "rg32ui", "rg32uint" }, { "rg32i", "rg32sint" }, { "rg32f", "rg32float" },
        { "rgba32ui", "rgba32uint" }, { "rgba32i", "rgba32sint" }, { "rgba32f", "rgba32float" },
    };
    const char* n = spv_image_format_name(format);
    for (int i = 0; n && (i < SKCC_COUNTOF(formats)); i++) {
        if (strcmp(n, formats[i].glsl) == 0) {
            return formats[i].wgsl;
        }
    }
    return 0;
}

static str_t texture_type(wg_t* c, const refl_texture_t* t) {
    const char* comp = (t->sample_type == SAMPLE_TYPE_SINT) ? "i32" : (t->sample_type == SAMPLE_TYPE_UINT) ? "u32" : "f32";
    if (t->sample_type == SAMPLE_TYPE_DEPTH) {
        switch (t->type) {
            case REFL_IMAGE_CUBE: return STR("texture_depth_cube");
            case REFL_IMAGE_ARRAY: return STR("texture_depth_2d_array");
            default: return t->multisampled ? STR("texture_depth_multisampled_2d") : STR("texture_depth_2d");
        }
    }
    const char* type = "texture_2d";
    switch (t->type) {
        case REFL_IMAGE_CUBE: type = "texture_cube"; break;
        case REFL_IMAGE_3D: type = "texture_3d"; break;
        case REFL_IMAGE_ARRAY: type = "texture_2d_array"; break;
        default: type = t->multisampled ? "texture_multisampled_2d" : "texture_2d"; break;
    }
    return str_fmt(c->g.a, "%s<%s>", type, comp);
}

static void global_decls(wg_t* c) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
    // structs
    for (const spv_inst_t* t = g->m->sections[SPV_SEC_GLOBALS].first; t; t = t->next) {
        if (t->op != SPV_OP_TYPE_STRUCT) {
            continue;
        }
        strbuf_t sb;
        sb_init(&sb, g->a);
        struct_layout(c, t->id, &sb);
        tg_line(g, "struct %.*s {", STR_ARG(tg_name(g, t->id)));
        sb_put(g->out, sb_str(&sb));
        tg_line(g, "}");
        tg_line(g, "");
    }
    // constant arrays and structs
    bool any = false;
    for (const spv_inst_t* k = g->m->sections[SPV_SEC_GLOBALS].first; k; k = k->next) {
        if ((k->op == SPV_OP_CONSTANT_COMPOSITE) && is_aggregate(c, k->type)) {
            tg_line(g, "const %.*s : %.*s = %.*s;", STR_ARG(tg_name(g, k->id)), STR_ARG(type_str(c, k->type, false)), STR_ARG(const_init(c, k->id)));
            any = true;
        }
    }
    if (any) {
        tg_line(g, "");
    }
    // resources
    any = false;
    for (int k = 0; k < b->ubs.len; k++) {
        const refl_ub_t* ub = &b->ubs.items[k];
        const spv_inst_t* st = tg_pointee(g, def(c, ub->var)->type);
        tg_line(g, "@group(%d) @binding(%d) var<uniform> %.*s : %.*s;", ub->wgsl_group, ub->wgsl_binding, STR_ARG(ub->inst_name), STR_ARG(tg_name(g, st->id)));
        any = true;
    }
    for (int k = 0; k < b->sbufs.len; k++) {
        const refl_sbuf_t* sb = &b->sbufs.items[k];
        const spv_inst_t* st = tg_pointee(g, def(c, sb->var)->type);
        tg_line(g, "@group(%d) @binding(%d) var<storage, %s> %.*s : %.*s;", sb->wgsl_group, sb->wgsl_binding, sb->readonly ? "read" : "read_write", STR_ARG(sb->inst_name),
            STR_ARG(tg_name(g, st->id)));
        any = true;
    }
    for (int k = 0; k < b->textures.len; k++) {
        const refl_texture_t* t = &b->textures.items[k];
        tg_line(g, "@group(%d) @binding(%d) var %.*s : %.*s;", t->wgsl_group, t->wgsl_binding, STR_ARG(t->name), STR_ARG(texture_type(c, t)));
        any = true;
    }
    for (int k = 0; k < b->simgs.len; k++) {
        const refl_simg_t* si = &b->simgs.items[k];
        const char* fmt = storage_format(si->format);
        if (!fmt) {
            need(c, str_fmt(g->a, "storage image format %s", spv_image_format_name(si->format)).ptr, false);
            fmt = "INVALID";
        }
        const char* dim = (si->type == REFL_IMAGE_3D) ? "texture_storage_3d" : (si->type == REFL_IMAGE_ARRAY) ? "texture_storage_2d_array" : "texture_storage_2d";
        const char* acc = si->writeonly ? "write" : tg_deco(g, si->var, SPV_DECO_NON_WRITABLE, 0) ? "read" : "read_write";
        tg_line(g, "@group(%d) @binding(%d) var %.*s : %s<%s, %s>;", si->wgsl_group, si->wgsl_binding, STR_ARG(si->name), dim, fmt, acc);
        any = true;
    }
    for (int k = 0; k < b->samplers.len; k++) {
        const refl_sampler_t* s = &b->samplers.items[k];
        const char* type = (s->type == SAMPLER_TYPE_COMPARISON) ? "sampler_comparison" : "sampler";
        tg_line(g, "@group(%d) @binding(%d) var %.*s : %s;", s->wgsl_group, s->wgsl_binding, STR_ARG(s->name), type);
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
        uint32_t type = tg_pointee(g, v->type)->id;
        str_t t = type_str(c, type, c->atomic_var[v->id]);
        if (v->ops[0] == SPV_SC_WORKGROUP) {
            tg_line(g, "var<workgroup> %.*s : %.*s;", STR_ARG(tg_name(g, v->id)), STR_ARG(t));
        } else if (v->num_ops > 1) {
            tg_line(g, "var<private> %.*s : %.*s = %.*s;", STR_ARG(tg_name(g, v->id)), STR_ARG(t), STR_ARG(const_init(c, v->ops[1])));
        } else {
            tg_line(g, "var<private> %.*s : %.*s;", STR_ARG(tg_name(g, v->id)), STR_ARG(t));
        }
        any = true;
    }
    if (any) {
        tg_line(g, "");
    }
}

// names that the reflection depends on
static void fix_names(wg_t* c) {
    tg_t* g = &c->g;
    const refl_bindings_t* b = &c->refl->bindings;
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

bool wgsl_gen(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, const refl_stage_t* refl, slang_t slang) {
    wg_t c;
    memset(&c, 0, sizeof(c));
    c.refl = refl;
    c.slang = slang;
    c.stage = refl->stage;
    strbuf_t sb;
    sb_init(&sb, a);
    tg_hooks_t hooks = { expr, constant, stmt, decl, kind, before_return, reserved, 0, prologue, type_name, 0 };
    tg_init(&c.g, a, d, loc, m, &sb, &hooks, &c);
    tg_t* g = &c.g;
    g->target = slang_name(slang);
    g->switch_no_fallthrough = true;
    c.atomic_member = arena_alloc(a, sizeof(uint64_t) * (g->bound + 1));
    memset(c.atomic_member, 0, sizeof(uint64_t) * (g->bound + 1));
    c.atomic_var = arena_alloc(a, sizeof(bool) * (g->bound + 1));
    memset(c.atomic_var, 0, sizeof(bool) * (g->bound + 1));
    if (!tg_module_info(g)) {
        return false;
    }
    if (!m->first_func || m->first_func->next) {
        tg_error(g, "internal error: WGSL output needs one function (run the optimizer)");
        return false;
    }
    for (const spv_block_t* b = m->first_func->first; b; b = b->next) {
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (atomic_name(i->op)) {
                mark_atomic(&c, i->ops[0]);
            }
        }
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
    if (c.dual_source) {
        tg_line(g, "enable dual_source_blending;");
    }
    tg_line(g, "diagnostic(off, derivative_uniformity);");
    tg_line(g, "");
    global_decls(&c);
    sb_put(&sb, sb_str(&io));
    if (c.has_out) {
        g->entry_ret = STR("stage_out");
    }
    switch (c.stage) {
        case STAGE_VS: tg_line(g, "@vertex"); break;
        case STAGE_FS: tg_line(g, "@fragment"); break;
        default: tg_line(g, "@compute @workgroup_size(%d, %d, %d)", refl->wg_size[0], refl->wg_size[1], refl->wg_size[2]); break;
    }
    tg_line(g, "fn main(%s)%s", c.has_in ? "stage_in : skcc_in" : "", c.has_out ? " -> skcc_out" : "");
    tg_function_body(g, m->first_func, true);
    *out = sb_str(&sb);
    return g->ok;
}
