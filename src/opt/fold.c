// LLM maintained
#include "opt/fold.h"
#include <math.h>
#include <string.h>

enum { MAX_COMPS = 16 };

typedef enum {
    K_NONE,
    K_BOOL,
    K_INT,      // signed 32-bit
    K_UINT,     // unsigned 32-bit
    K_FLOAT,    // 32-bit
} kind_t;

typedef struct {
    kind_t kind;
    int n;                      // 1 for scalars
    uint32_t v[MAX_COMPS];      // bit patterns (bool: 0 or 1)
} cval_t;

typedef struct {
    spv_module_t* m;
    arena_t* a;
    uint32_t* map;              // id -> replacement id, 0: none
    uint32_t map_len;
    // store-to-load forwarding in a block: last stored value per Function variable
    uint32_t* stored;
    uint32_t* stamp;            // block number of 'stored'
    uint32_t block_num;
    bool changed;
} fold_t;

static float as_f(uint32_t w) {
    float f;
    memcpy(&f, &w, 4);
    return f;
}

static uint32_t from_f(float f) {
    uint32_t w;
    memcpy(&w, &f, 4);
    return w;
}

// --- types and constants ---

static kind_t scalar_kind(const spv_module_t* m, uint32_t type, int* n) {
    const spv_inst_t* t = spv_def(m, type);
    *n = 1;
    if (t && (t->op == SPV_OP_TYPE_VECTOR)) {
        *n = (int)t->ops[1];
        t = spv_def(m, t->ops[0]);
    }
    if (!t) {
        return K_NONE;
    }
    switch (t->op) {
        case SPV_OP_TYPE_BOOL: return K_BOOL;
        case SPV_OP_TYPE_INT: return (t->ops[0] != 32) ? K_NONE : (t->ops[1] ? K_INT : K_UINT);
        case SPV_OP_TYPE_FLOAT: return (t->ops[0] != 32) ? K_NONE : K_FLOAT;
        default: return K_NONE;
    }
}

// constant value of an id (scalar or vector, 32-bit), false when not constant
static bool get_const(const fold_t* c, uint32_t id, cval_t* out) {
    const spv_inst_t* d = spv_def(c->m, id);
    if (!d) {
        return false;
    }
    int n = 0;
    out->kind = scalar_kind(c->m, d->type, &n);
    out->n = n;
    if ((out->kind == K_NONE) || (n < 1) || (n > MAX_COMPS)) {
        return false;
    }
    // scalar constants have a scalar type
    bool scalar_op = (d->op == SPV_OP_CONSTANT_TRUE) || (d->op == SPV_OP_CONSTANT_FALSE) || (d->op == SPV_OP_CONSTANT);
    SKCC_ASSERT(!scalar_op || (n == 1));
    switch (d->op) {
        case SPV_OP_CONSTANT_TRUE:
            out->v[0] = 1;
            return true;
        case SPV_OP_CONSTANT_FALSE:
            out->v[0] = 0;
            return true;
        case SPV_OP_CONSTANT:
            out->v[0] = d->ops[0];
            return true;
        case SPV_OP_CONSTANT_NULL:
            memset(out->v, 0, sizeof(out->v));
            return true;
        case SPV_OP_CONSTANT_COMPOSITE:
            for (int i = 0; i < n; i++) {
                cval_t e;
                if (!get_const(c, d->ops[i], &e) || (e.n != 1)) {
                    return false;
                }
                out->v[i] = e.v[0];
            }
            return true;
        default:
            return false;
    }
}

static uint32_t make_const(fold_t* c, uint32_t type, const cval_t* v) {
    spv_module_t* m = c->m;
    const spv_inst_t* t = spv_def(m, type);
    uint32_t st = (t->op == SPV_OP_TYPE_VECTOR) ? t->ops[0] : type;
    SKCC_ASSERT((v->n >= 1) && (v->n <= MAX_COMPS));
    uint32_t comps[MAX_COMPS];
    for (int i = 0; i < v->n; i++) {
        if (v->kind == K_BOOL) {
            comps[i] = spv_constant(m, v->v[i] ? SPV_OP_CONSTANT_TRUE : SPV_OP_CONSTANT_FALSE, st, 0, 0);
        } else {
            comps[i] = spv_constant(m, SPV_OP_CONSTANT, st, &v->v[i], 1);
        }
    }
    if (t->op != SPV_OP_TYPE_VECTOR) {
        return comps[0];
    }
    return spv_constant(m, SPV_OP_CONSTANT_COMPOSITE, type, comps, v->n);
}

// --- component operations ---

// one component of a unary operation; false: not folded
static bool unary(uint16_t op, kind_t k, uint32_t a, uint32_t* r) {
    float fa = as_f(a);
    switch (op) {
        case SPV_OP_S_NEGATE: *r = (uint32_t)0 - a; return true;
        case SPV_OP_F_NEGATE: *r = from_f(-fa); return true;
        case SPV_OP_NOT: *r = ~a; return true;
        case SPV_OP_LOGICAL_NOT: *r = !a; return true;
        case SPV_OP_BITCAST: *r = a; return true;
        case SPV_OP_CONVERT_S_TO_F: *r = from_f((float)(int32_t)a); return true;
        case SPV_OP_CONVERT_U_TO_F: *r = from_f((float)a); return true;
        case SPV_OP_CONVERT_F_TO_S:
            if (!(fa > -2147483649.0f) || !(fa < 2147483648.0f)) {
                return false;   // out of range: undefined
            }
            *r = (uint32_t)(int32_t)fa;
            return true;
        case SPV_OP_CONVERT_F_TO_U:
            if (!(fa > -1.0f) || !(fa < 4294967296.0f)) {
                return false;
            }
            *r = (uint32_t)fa;
            return true;
        default:
            (void)k;
            return false;
    }
}

// one component of a binary operation; false: not folded
static bool binary(uint16_t op, uint32_t a, uint32_t b, uint32_t* r) {
    float fa = as_f(a), fb = as_f(b);
    int32_t sa = (int32_t)a, sb = (int32_t)b;
    switch (op) {
        case SPV_OP_I_ADD: *r = a + b; return true;
        case SPV_OP_I_SUB: *r = a - b; return true;
        case SPV_OP_I_MUL: *r = a * b; return true;
        case SPV_OP_U_DIV:
            if (b == 0) {
                return false;
            }
            *r = a / b;
            return true;
        case SPV_OP_U_MOD:
            if (b == 0) {
                return false;
            }
            *r = a % b;
            return true;
        case SPV_OP_S_DIV:
        case SPV_OP_S_REM:
        case SPV_OP_S_MOD:
            if ((sb == 0) || ((sa == INT32_MIN) && (sb == -1))) {
                return false;
            }
            if (op == SPV_OP_S_DIV) {
                *r = (uint32_t)(sa / sb);
            } else {
                int32_t rem = sa % sb;
                if ((op == SPV_OP_S_MOD) && (rem != 0) && ((rem < 0) != (sb < 0))) {
                    rem += sb;
                }
                *r = (uint32_t)rem;
            }
            return true;
        case SPV_OP_F_ADD: *r = from_f(fa + fb); return true;
        case SPV_OP_F_SUB: *r = from_f(fa - fb); return true;
        case SPV_OP_F_MUL: *r = from_f(fa * fb); return true;
        case SPV_OP_F_DIV:
            if (fb == 0.0f) {
                return false;
            }
            *r = from_f(fa / fb);
            return true;
        case SPV_OP_SHIFT_LEFT_LOGICAL:
            if (b >= 32) {
                return false;
            }
            *r = a << b;
            return true;
        case SPV_OP_SHIFT_RIGHT_LOGICAL:
            if (b >= 32) {
                return false;
            }
            *r = a >> b;
            return true;
        case SPV_OP_SHIFT_RIGHT_ARITHMETIC:
            if (b >= 32) {
                return false;
            }
            *r = (sa < 0) ? ~(~a >> b) : (a >> b);
            return true;
        case SPV_OP_BITWISE_OR: *r = a | b; return true;
        case SPV_OP_BITWISE_XOR: *r = a ^ b; return true;
        case SPV_OP_BITWISE_AND: *r = a & b; return true;
        case SPV_OP_LOGICAL_OR: *r = a || b; return true;
        case SPV_OP_LOGICAL_AND: *r = a && b; return true;
        case SPV_OP_LOGICAL_EQUAL: *r = (a == b); return true;
        case SPV_OP_LOGICAL_NOT_EQUAL: *r = (a != b); return true;
        case SPV_OP_I_EQUAL: *r = (a == b); return true;
        case SPV_OP_I_NOT_EQUAL: *r = (a != b); return true;
        case SPV_OP_U_GREATER_THAN: *r = (a > b); return true;
        case SPV_OP_U_GREATER_THAN_EQUAL: *r = (a >= b); return true;
        case SPV_OP_U_LESS_THAN: *r = (a < b); return true;
        case SPV_OP_U_LESS_THAN_EQUAL: *r = (a <= b); return true;
        case SPV_OP_S_GREATER_THAN: *r = (sa > sb); return true;
        case SPV_OP_S_GREATER_THAN_EQUAL: *r = (sa >= sb); return true;
        case SPV_OP_S_LESS_THAN: *r = (sa < sb); return true;
        case SPV_OP_S_LESS_THAN_EQUAL: *r = (sa <= sb); return true;
        // C compares are ordered (false for NaN), except '!='
        case SPV_OP_F_ORD_EQUAL: *r = (fa == fb); return true;
        case SPV_OP_F_ORD_NOT_EQUAL: *r = (fa < fb) || (fa > fb); return true;
        case SPV_OP_F_UNORD_NOT_EQUAL: *r = (fa != fb); return true;
        case SPV_OP_F_ORD_LESS_THAN: *r = (fa < fb); return true;
        case SPV_OP_F_ORD_GREATER_THAN: *r = (fa > fb); return true;
        case SPV_OP_F_ORD_LESS_THAN_EQUAL: *r = (fa <= fb); return true;
        case SPV_OP_F_ORD_GREATER_THAN_EQUAL: *r = (fa >= fb); return true;
        default: return false;
    }
}

// GLSL.std.450 functions with exact results; args: 1..3 constants
static bool ext_comp(uint32_t inst, const uint32_t* x, uint32_t* r) {
    float f0 = as_f(x[0]), f1 = as_f(x[1]), f2 = as_f(x[2]);
    int32_t s0 = (int32_t)x[0], s1 = (int32_t)x[1], s2 = (int32_t)x[2];
    switch (inst) {
        case SPV_GLSL_F_ABS: *r = x[0] & 0x7FFFFFFFu; return true;
        case SPV_GLSL_S_ABS: *r = (s0 < 0) ? (uint32_t)0 - x[0] : x[0]; return true;
        case SPV_GLSL_F_SIGN:
            if (f0 != f0) {
                return false;
            }
            *r = from_f((f0 > 0.0f) ? 1.0f : (f0 < 0.0f) ? -1.0f : 0.0f);
            return true;
        case SPV_GLSL_S_SIGN: *r = (uint32_t)((s0 > 0) ? 1 : (s0 < 0) ? -1 : 0); return true;
        case SPV_GLSL_FLOOR: *r = from_f(floorf(f0)); return true;
        case SPV_GLSL_CEIL: *r = from_f(ceilf(f0)); return true;
        case SPV_GLSL_TRUNC: *r = from_f(truncf(f0)); return true;
        case SPV_GLSL_F_MIN:
        case SPV_GLSL_F_MAX:
        case SPV_GLSL_F_CLAMP:
            if ((f0 != f0) || (f1 != f1) || ((inst == SPV_GLSL_F_CLAMP) && (f2 != f2))) {
                return false;   // NaN results differ between GPUs
            }
            if (inst == SPV_GLSL_F_MIN) {
                *r = from_f((f1 < f0) ? f1 : f0);
            } else if (inst == SPV_GLSL_F_MAX) {
                *r = from_f((f1 > f0) ? f1 : f0);
            } else {
                if (f1 > f2) {
                    return false;   // undefined
                }
                *r = from_f((f0 < f1) ? f1 : (f0 > f2) ? f2 : f0);
            }
            return true;
        case SPV_GLSL_S_MIN: *r = (uint32_t)((s1 < s0) ? s1 : s0); return true;
        case SPV_GLSL_S_MAX: *r = (uint32_t)((s1 > s0) ? s1 : s0); return true;
        case SPV_GLSL_U_MIN: *r = (x[1] < x[0]) ? x[1] : x[0]; return true;
        case SPV_GLSL_U_MAX: *r = (x[1] > x[0]) ? x[1] : x[0]; return true;
        case SPV_GLSL_S_CLAMP:
            if (s1 > s2) {
                return false;
            }
            *r = (uint32_t)((s0 < s1) ? s1 : (s0 > s2) ? s2 : s0);
            return true;
        case SPV_GLSL_U_CLAMP:
            if (x[1] > x[2]) {
                return false;
            }
            *r = (x[0] < x[1]) ? x[1] : (x[0] > x[2]) ? x[2] : x[0];
            return true;
        case SPV_GLSL_STEP:
            if ((f0 != f0) || (f1 != f1)) {
                return false;
            }
            *r = from_f((f1 < f0) ? 0.0f : 1.0f);
            return true;
        default:
            return false;
    }
}

// --- instruction folding ---

static uint32_t fold_composite(fold_t* c, const spv_inst_t* i) {
    const spv_inst_t* t = spv_def(c->m, i->type);
    if (t->op == SPV_OP_TYPE_VECTOR) {
        // flatten scalar and vector parts
        cval_t r;
        int n = 0;
        r.kind = scalar_kind(c->m, i->type, &n);
        if ((r.kind == K_NONE) || (n > MAX_COMPS)) {
            return 0;
        }
        r.n = 0;
        for (int k = 0; k < i->num_ops; k++) {
            cval_t p;
            if (!get_const(c, i->ops[k], &p)) {
                return 0;
            }
            for (int q = 0; (q < p.n) && (r.n < n); q++) {
                r.v[r.n++] = p.v[q];
            }
        }
        return (r.n == n) ? make_const(c, i->type, &r) : 0;
    }
    if ((t->op != SPV_OP_TYPE_MATRIX) && (t->op != SPV_OP_TYPE_ARRAY) && (t->op != SPV_OP_TYPE_STRUCT)) {
        return 0;
    }
    for (int k = 0; k < i->num_ops; k++) {
        const spv_inst_t* d = spv_def(c->m, i->ops[k]);
        bool is_const = d && ((d->op == SPV_OP_CONSTANT) || (d->op == SPV_OP_CONSTANT_TRUE) || (d->op == SPV_OP_CONSTANT_FALSE) ||
                              (d->op == SPV_OP_CONSTANT_COMPOSITE) || (d->op == SPV_OP_CONSTANT_NULL));
        if (!is_const) {
            return 0;
        }
    }
    return spv_constant(c->m, SPV_OP_CONSTANT_COMPOSITE, i->type, i->ops, i->num_ops);
}

static uint32_t fold_extract(fold_t* c, const spv_inst_t* i) {
    uint32_t id = i->ops[0];
    for (int k = 1; k < i->num_ops; k++) {
        const spv_inst_t* d = spv_def(c->m, id);
        if (!d) {
            return 0;
        }
        uint32_t idx = i->ops[k];
        if ((d->op == SPV_OP_CONSTANT_COMPOSITE) && (idx < (uint32_t)d->num_ops)) {
            id = d->ops[idx];
        } else if ((d->op == SPV_OP_COMPOSITE_CONSTRUCT) && (idx < (uint32_t)d->num_ops)) {
            // a vector made of vectors has fewer parts than components
            const spv_inst_t* t = spv_def(c->m, d->type);
            if ((t->op == SPV_OP_TYPE_VECTOR) && (t->ops[1] != (uint32_t)d->num_ops)) {
                return 0;
            }
            id = d->ops[idx];
        } else {
            return 0;
        }
    }
    return id;
}

static uint32_t fold_shuffle(fold_t* c, const spv_inst_t* i) {
    cval_t a, b, r;
    if (!get_const(c, i->ops[0], &a) || !get_const(c, i->ops[1], &b)) {
        return 0;
    }
    r.kind = a.kind;
    r.n = i->num_ops - 2;
    for (int k = 0; k < r.n; k++) {
        uint32_t s = i->ops[2 + k];
        if (s == 0xFFFFFFFFu) {
            return 0;
        }
        r.v[k] = (s < (uint32_t)a.n) ? a.v[s] : b.v[s - (uint32_t)a.n];
    }
    return make_const(c, i->type, &r);
}

static bool is_value(const cval_t* v, uint32_t x) {
    for (int k = 0; k < v->n; k++) {
        if (v->v[k] != x) {
            return false;
        }
    }
    return true;
}

// integer identities and logical short cuts with one constant operand
static uint32_t fold_identity(fold_t* c, const spv_inst_t* i) {
    cval_t a, b;
    bool ca = get_const(c, i->ops[0], &a);
    bool cb = get_const(c, i->ops[1], &b);
    if (ca == cb) {
        return 0;
    }
    // SPIR-V allows mixed signedness: the replacement needs the result type
    const spv_inst_t* d0 = spv_def(c->m, i->ops[0]);
    const spv_inst_t* d1 = spv_def(c->m, i->ops[1]);
    if (!d0 || !d1 || (d0->type != i->type) || (d1->type != i->type)) {
        return 0;
    }
    uint32_t other = ca ? i->ops[1] : i->ops[0];
    const cval_t* k = ca ? &a : &b;
    switch (i->op) {
        case SPV_OP_I_ADD:
            return is_value(k, 0) ? other : 0;
        case SPV_OP_I_SUB:
            return (cb && is_value(k, 0)) ? other : 0;
        case SPV_OP_I_MUL:
            if (is_value(k, 1)) {
                return other;
            }
            return is_value(k, 0) ? (ca ? i->ops[0] : i->ops[1]) : 0;
        case SPV_OP_LOGICAL_AND:
            return is_value(k, 1) ? other : is_value(k, 0) ? (ca ? i->ops[0] : i->ops[1]) : 0;
        case SPV_OP_LOGICAL_OR:
            return is_value(k, 0) ? other : is_value(k, 1) ? (ca ? i->ops[0] : i->ops[1]) : 0;
        default:
            return 0;
    }
}

// the replacement id of an instruction, 0: not folded
static uint32_t fold_inst(fold_t* c, const spv_inst_t* i) {
    cval_t a, b, r;
    switch (i->op) {
        case SPV_OP_COPY_OBJECT:
            return i->ops[0];
        case SPV_OP_COMPOSITE_CONSTRUCT:
            return fold_composite(c, i);
        case SPV_OP_COMPOSITE_EXTRACT:
            return fold_extract(c, i);
        case SPV_OP_VECTOR_SHUFFLE:
            return fold_shuffle(c, i);
        case SPV_OP_SELECT: {
            if (!get_const(c, i->ops[0], &a)) {
                return 0;
            }
            if (a.n == 1) {
                return a.v[0] ? i->ops[1] : i->ops[2];
            }
            cval_t x, y;
            if (!get_const(c, i->ops[1], &x) || !get_const(c, i->ops[2], &y) || (x.n != a.n)) {
                return 0;
            }
            r = x;
            for (int k = 0; k < r.n; k++) {
                r.v[k] = a.v[k] ? x.v[k] : y.v[k];
            }
            return make_const(c, i->type, &r);
        }
        case SPV_OP_VECTOR_TIMES_SCALAR:
            if (!get_const(c, i->ops[0], &a) || !get_const(c, i->ops[1], &b) || (a.kind != K_FLOAT)) {
                return 0;
            }
            r = a;
            for (int k = 0; k < r.n; k++) {
                r.v[k] = from_f(as_f(a.v[k]) * as_f(b.v[0]));
            }
            return make_const(c, i->type, &r);
        case SPV_OP_EXT_INST: {
            if ((i->ops[0] != c->m->glsl_ext) || (i->num_ops < 3) || (i->num_ops > 5)) {
                return 0;
            }
            int na = i->num_ops - 2;
            cval_t args[3];
            for (int k = 0; k < na; k++) {
                if (!get_const(c, i->ops[2 + k], &args[k])) {
                    return 0;
                }
            }
            int n = 0;
            r.kind = scalar_kind(c->m, i->type, &n);
            r.n = n;
            if (r.kind == K_NONE) {
                return 0;
            }
            for (int q = 0; q < n; q++) {
                uint32_t x[3] = { 0, 0, 0 };
                for (int k = 0; k < na; k++) {
                    // scalar arguments (step edge, clamp bounds) splat
                    x[k] = (args[k].n == 1) ? args[k].v[0] : args[k].v[q];
                }
                if (!ext_comp(i->ops[1], x, &r.v[q])) {
                    return 0;
                }
            }
            return make_const(c, i->type, &r);
        }
        default:
            break;
    }
    int n = 0;
    kind_t rk = scalar_kind(c->m, i->type, &n);
    if ((rk == K_NONE) || (n > MAX_COMPS) || (i->num_ops < 1) || (i->num_ops > 2)) {
        return 0;
    }
    const spv_inst_t* d0 = spv_def(c->m, i->ops[0]);
    if (!d0 || !d0->type) {
        return 0;
    }
    if (i->num_ops == 1) {
        if (!get_const(c, i->ops[0], &a) || (a.n != n)) {
            return 0;
        }
        r.kind = rk;
        r.n = n;
        for (int k = 0; k < n; k++) {
            if (!unary(i->op, a.kind, a.v[k], &r.v[k])) {
                return 0;
            }
        }
        return make_const(c, i->type, &r);
    }
    if (!get_const(c, i->ops[0], &a) || !get_const(c, i->ops[1], &b)) {
        return (rk != K_FLOAT) ? fold_identity(c, i) : 0;
    }
    if ((a.n != n) || (b.n != n)) {
        return 0;
    }
    r.kind = rk;
    r.n = n;
    for (int k = 0; k < n; k++) {
        if (!binary(i->op, a.v[k], b.v[k], &r.v[k])) {
            return 0;
        }
    }
    return make_const(c, i->type, &r);
}

// --- branches ---

static bool is_loop_header(const spv_func_t* f, uint32_t label) {
    for (const spv_block_t* b = f->first; b; b = b->next) {
        if (b->label == label) {
            const spv_inst_t* t = spv_block_terminator(b);
            return t && t->prev && (t->prev->op == SPV_OP_LOOP_MERGE);
        }
    }
    return false;
}

static void fold_branch(fold_t* c, const spv_func_t* f, spv_block_t* b) {
    spv_inst_t* t = spv_block_terminator(b);
    if (!t) {
        return;
    }
    spv_inst_t* mi = t->prev;
    cval_t v;
    if ((t->op == SPV_OP_BRANCH_CONDITIONAL) && get_const(c, t->ops[0], &v)) {
        uint32_t target = v.v[0] ? t->ops[1] : t->ops[2];
        // keep loop headers (no merge before the branch) and back edges
        if ((mi && (mi->op == SPV_OP_LOOP_MERGE)) || is_loop_header(f, t->ops[1]) || is_loop_header(f, t->ops[2])) {
            return;
        }
        if (mi && (mi->op == SPV_OP_SELECTION_MERGE)) {
            spv_list_remove(&b->insts, mi);
        }
        t->op = SPV_OP_BRANCH;
        t->ops[0] = target;
        t->num_ops = 1;
        c->changed = true;
        return;
    }
    if ((t->op == SPV_OP_SWITCH) && (t->num_ops > 2) && get_const(c, t->ops[0], &v)) {
        // a switch with only the taken target: 'break' in the cases stays valid
        uint32_t target = t->ops[1];
        for (int k = 2; k + 1 < t->num_ops; k += 2) {
            if (t->ops[k] == v.v[0]) {
                target = t->ops[k + 1];
            }
        }
        t->ops[1] = target;
        t->num_ops = 2;
        c->changed = true;
    }
}

// Function variable under a pointer (direct or through access chains), 0: none
static uint32_t root_var(const fold_t* c, uint32_t ptr) {
    for (int guard = 0; guard < 64; guard++) {
        const spv_inst_t* d = spv_def(c->m, ptr);
        if (!d) {
            return 0;
        }
        if (d->op == SPV_OP_ACCESS_CHAIN) {
            ptr = d->ops[0];
            continue;
        }
        return ((d->op == SPV_OP_VARIABLE) && (d->ops[0] == SPV_SC_FUNCTION) && (ptr < c->map_len)) ? ptr : 0;
    }
    return 0;
}

// forwarding of stored values to loads in the same block
static void forward(fold_t* c, const spv_inst_t* i) {
    switch (i->op) {
        case SPV_OP_STORE: {
            uint32_t v = root_var(c, i->ops[0]);
            if (!v) {
                break;
            }
            if (v == i->ops[0]) {
                c->stored[v] = i->ops[1];
                c->stamp[v] = c->block_num;
            } else {
                c->stamp[v] = 0;    // a part changes
            }
            break;
        }
        case SPV_OP_LOAD: {
            uint32_t v = i->ops[0];
            if ((v < c->map_len) && (c->stamp[v] == c->block_num) && (i->num_ops == 1) && (root_var(c, v) == v)) {
                c->map[i->id] = c->stored[v];
            }
            break;
        }
        case SPV_OP_FUNCTION_CALL:
            // the callee can write through pointer arguments
            c->block_num++;
            break;
        default:
            break;
    }
}

bool fold_run(spv_module_t* m) {
    fold_t c;
    memset(&c, 0, sizeof(c));
    c.m = m;
    c.a = m->arena;
    c.map_len = m->bound;
    c.map = ARENA_NEW_N(c.a, uint32_t, c.map_len);
    memset(c.map, 0, sizeof(uint32_t) * c.map_len);
    c.stored = ARENA_NEW_N(c.a, uint32_t, c.map_len);
    c.stamp = ARENA_NEW_N(c.a, uint32_t, c.map_len);
    memset(c.stamp, 0, sizeof(uint32_t) * c.map_len);
    int buf[64];
    for (spv_func_t* f = m->first_func; f; f = f->next) {
        for (spv_block_t* b = f->first; b; b = b->next) {
            c.block_num++;
            for (spv_inst_t* i = b->insts.first; i; i = i->next) {
                int* ix = (i->num_ops <= 64) ? buf : ARENA_NEW_N(c.a, int, i->num_ops);
                int n = spv_id_operands(i, ix);
                for (int k = 0; k < n; k++) {
                    uint32_t id = i->ops[ix[k]];
                    if ((id < c.map_len) && c.map[id]) {
                        i->ops[ix[k]] = c.map[id];
                        c.changed = true;
                    }
                }
                forward(&c, i);
                if (i->id && (i->id < c.map_len) && (i->op != SPV_OP_VARIABLE) && (i->op != SPV_OP_LOAD)) {
                    uint32_t r = fold_inst(&c, i);
                    if (r && (r != i->id)) {
                        c.map[i->id] = r;
                    }
                }
            }
            fold_branch(&c, f, b);
        }
    }
    return c.changed;
}
