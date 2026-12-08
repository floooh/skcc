// LLM maintained
#include "front/sema.h"
#include "front/lex.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

typedef struct {
    str_t name;
    sym_t* sym;
} scope_entry_t;

// layout defaults of 'layout(...) uniform;' and 'layout(...) buffer;'
typedef struct {
    bool row_major;
    bool std430;
} block_defaults_t;

typedef struct {
    sema_t* s;
    arena_t* a;
    diag_t* d;
    types_t* ts;
    ARR(scope_entry_t) names;
    ARR(int) scopes;
    sym_t* func;                // current function
    int loop_depth;
    int break_depth;            // loops and switches
    int next_id;
    block_defaults_t uniform_defaults;
    block_defaults_t buffer_defaults;
    ARR(ast_node_t*) blocks;    // declared interface blocks (duplicate block names)
    sym_list_t implicit;        // implicitly sized arrays
    sym_list_t global_calls;    // functions called by global initializers (run in main)
    bool has_push_constant;
    bool local_size_set[3];
    bool local_size_declared;   // a local_size_* layout was seen
} ctx_t;

// --- errors and names ---

static void error(ctx_t* c, src_loc_t loc, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    str_t msg = str_vfmt(c->a, fmt, args);
    va_end(args);
    diag_error(c->d, loc, "%.*s", STR_ARG(msg));
}

static const char* tname(ctx_t* c, const type_t* t) {
    return types_name(c->a, t).ptr;
}

static const char* cname(ctx_t* c, str_t s) {
    return str_cstr(c->a, s);
}

static const char* stage_name(stage_t st) {
    static const char* names[STAGE_NUM] = { "vertex", "fragment", "compute" };
    return names[st];
}

const char* sema_storage_name(storage_t st) {
    static const char* names[] = {
        "none", "local", "param", "global", "const", "spec_const", "in", "out", "uniform",
        "push_constant", "buffer", "shared",
    };
    SKCC_ASSERT((st >= 0) && (st < SKCC_COUNTOF(names)));
    return names[st];
}

// --- scopes and symbols ---

static void push_scope(ctx_t* c) {
    arr_push(c->a, &c->scopes, c->names.len);
}

static void pop_scope(ctx_t* c) {
    SKCC_ASSERT(c->scopes.len > 0);
    c->names.len = arr_last(&c->scopes);
    c->scopes.len--;
}

static bool is_global_scope(const ctx_t* c) {
    return c->scopes.len == 1;
}

static sym_t* new_sym(ctx_t* c, sym_kind_t kind, str_t name, src_loc_t loc) {
    sym_t* s = ARENA_NEW(c->a, sym_t);
    s->kind = kind;
    s->name = name;
    s->loc = loc;
    s->id = c->next_id++;
    s->location = -1;
    s->binding = -1;
    s->set = -1;
    s->max_index = -1;
    s->member = -1;
    return s;
}

static sym_t* lookup(ctx_t* c, str_t name) {
    for (int i = c->names.len - 1; i >= 0; i--) {
        if (str_eq(c->names.items[i].name, name)) {
            return c->names.items[i].sym;
        }
    }
    return 0;
}

static sym_t* lookup_current(ctx_t* c, str_t name) {
    int start = (c->scopes.len > 0) ? arr_last(&c->scopes) : 0;
    for (int i = c->names.len - 1; i >= start; i--) {
        if (str_eq(c->names.items[i].name, name)) {
            return c->names.items[i].sym;
        }
    }
    return 0;
}

static bool check_name(ctx_t* c, str_t name, src_loc_t loc) {
    if (str_starts_with(name, STR("gl_"))) {
        error(c, loc, "identifiers starting with 'gl_' are reserved ('%s')", cname(c, name));
        return false;
    }
    return true;
}

// add a symbol to the current scope, error on redefinition
static void declare(ctx_t* c, sym_t* sym) {
    if (sym->name.len == 0) {
        return;
    }
    sym_t* old = lookup_current(c, sym->name);
    if (old && !((old->kind == SYM_FUNC) && (sym->kind == SYM_FUNC))) {
        error(c, sym->loc, "redefinition of '%s'", cname(c, sym->name));
        return;
    }
    scope_entry_t e = { sym->name, sym };
    arr_push(c->a, &c->names, e);
}

// symbol of a built-in variable, made on first use; NULL when there is none
static sym_t* builtin_sym(ctx_t* c, str_t name) {
    for (int i = 0; i < c->s->globals.len; i++) {
        sym_t* g = c->s->globals.items[i];
        if (g->builtin && str_eq(g->name, name)) {
            return g;
        }
    }
    builtin_var_t v;
    if (!builtins_find_var(&c->s->builtins, name, c->s->stage, &v)) {
        return 0;
    }
    sym_t* s = new_sym(c, SYM_VAR, name, c->s->root->loc);
    s->builtin = true;
    s->type = v.type;
    s->storage = (v.kind == BVAR_IN) ? STORAGE_IN : (v.kind == BVAR_OUT) ? STORAGE_OUT : STORAGE_CONST;
    if (v.kind == BVAR_CONST) {
        if (str_eq_cstr(name, "gl_WorkGroupSize")) {
            const_val_t* cv = types_new_const(c->a, v.type);
            for (int i = 0; i < 3; i++) {
                cv->v[i].u = (uint32_t)c->s->local_size[i];
            }
            bool spec = (c->s->local_size_id[0] >= 0) || (c->s->local_size_id[1] >= 0) || (c->s->local_size_id[2] >= 0);
            s->constness = spec ? AST_CONST_SPEC : AST_CONST_FULL;
            s->cval = cv;
        } else {
            s->constness = AST_CONST_FULL;
            s->cval = v.value;
        }
    }
    if ((s->type->kind == TYPE_ARRAY) && (s->type->count == 0)) {
        arr_push(c->a, &c->implicit, s);
    }
    arr_push(c->a, &c->s->globals, s);
    return s;
}

// --- literals ---

static bool parse_int_lit(ctx_t* c, const ast_node_t* n, uint32_t* out) {
    str_t t = n->text;
    if ((t.len > 0) && ((t.ptr[t.len - 1] == 'u') || (t.ptr[t.len - 1] == 'U'))) {
        t.len--;
    }
    int base = 10;
    int i = 0;
    if ((t.len > 1) && (t.ptr[0] == '0') && ((t.ptr[1] == 'x') || (t.ptr[1] == 'X'))) {
        base = 16;
        i = 2;
    } else if ((t.len > 1) && (t.ptr[0] == '0')) {
        base = 8;
        i = 1;
    }
    uint64_t v = 0;
    for (; i < t.len; i++) {
        char ch = t.ptr[i];
        int dgt = ((ch >= '0') && (ch <= '9')) ? (ch - '0') : ((ch | 32) >= 'a' && (ch | 32) <= 'f') ? ((ch | 32) - 'a' + 10) : 99;
        if (dgt >= base) {
            error(c, n->loc, "invalid digit in integer literal '%s'", cname(c, n->text));
            return false;
        }
        v = v * (uint64_t)base + (uint64_t)dgt;
        if (v > 0xFFFFFFFFull) {
            error(c, n->loc, "integer literal '%s' does not fit in 32 bits", cname(c, n->text));
            return false;
        }
    }
    *out = (uint32_t)v;
    return true;
}

// --- constant helpers ---

// set the folded value; a specialization constant expression keeps its constness
static void set_const(ast_node_t* n, const_val_t* cv) {
    if (n->constness != AST_CONST_SPEC) {
        n->constness = AST_CONST_FULL;
    }
    n->cval = cv;
}

static const_val_t* scalar_const(ctx_t* c, type_kind_t k, scalar_val_t v) {
    const_val_t* cv = types_new_const(c->a, types_scalar(c->ts, k));
    cv->v[0] = v;
    return cv;
}

static uint8_t min_constness(uint8_t a, uint8_t b) {
    return (a < b) ? a : b;
}

// integer value of a folded scalar int/uint constant expression
static bool const_int(const ast_node_t* n, int64_t* out) {
    if (!n->ty || !n->cval || !types_is_scalar(n->ty) || ((n->ty->kind != TYPE_INT) && (n->ty->kind != TYPE_UINT))) {
        return false;
    }
    *out = types_val_as_int(n->ty->kind, n->cval->v[0]);
    return true;
}

static bool is_float_kind(type_kind_t k) {
    return (k == TYPE_FLOAT) || (k == TYPE_DOUBLE);
}

static scalar_val_t from_double(type_kind_t k, double d) {
    scalar_val_t v;
    memset(&v, 0, sizeof(v));
    if (k == TYPE_FLOAT) {
        v.f = (float)d;
    } else {
        v.d = d;
    }
    return v;
}

// one scalar operation of a binary operator; result kind is k or bool
static bool fold_scalar_op(int op, type_kind_t k, scalar_val_t x, scalar_val_t y, scalar_val_t* r) {
    memset(r, 0, sizeof(*r));
    if (is_float_kind(k)) {
        double a = types_val_as_double(k, x);
        double b = types_val_as_double(k, y);
        double v = 0.0;
        switch (op) {
            case TOK_PLUS: v = a + b; break;
            case TOK_MINUS: v = a - b; break;
            case TOK_STAR: v = a * b; break;
            case TOK_SLASH: v = a / b; break;
            case TOK_LT: r->b = a < b; return true;
            case TOK_GT: r->b = a > b; return true;
            case TOK_LE: r->b = a <= b; return true;
            case TOK_GE: r->b = a >= b; return true;
            case TOK_EQ: r->b = a == b; return true;
            case TOK_NE: r->b = a != b; return true;
            default: return false;
        }
        if (k == TYPE_FLOAT) {
            // float arithmetic in float precision
            float fa = x.f, fb = y.f;
            switch (op) {
                case TOK_PLUS: r->f = fa + fb; break;
                case TOK_MINUS: r->f = fa - fb; break;
                case TOK_STAR: r->f = fa * fb; break;
                default: r->f = fa / fb; break;
            }
        } else {
            r->d = v;
        }
        return true;
    }
    if (k == TYPE_BOOL) {
        switch (op) {
            case TOK_AND: r->b = x.b && y.b; return true;
            case TOK_OR: r->b = x.b || y.b; return true;
            case TOK_XOR: r->b = x.b != y.b; return true;
            case TOK_EQ: r->b = x.b == y.b; return true;
            case TOK_NE: r->b = x.b != y.b; return true;
            default: return false;
        }
    }
    // int and uint: 32-bit wrap-around arithmetic
    bool sgn = (k == TYPE_INT);
    uint32_t a = x.u, b = y.u;
    switch (op) {
        case TOK_PLUS: r->u = a + b; return true;
        case TOK_MINUS: r->u = a - b; return true;
        case TOK_STAR: r->u = a * b; return true;
        case TOK_SLASH:
        case TOK_PERCENT:
            if (b == 0) {
                // as glslang: x / 0 gives the largest value, x % 0 gives x
                if (op == TOK_PERCENT) {
                    r->u = a;
                } else {
                    r->u = sgn ? 0x7FFFFFFFu : 0xFFFFFFFFu;
                }
                return true;
            }
            if (sgn) {
                if ((x.i == INT32_MIN) && (y.i == -1)) {
                    r->i = (op == TOK_SLASH) ? INT32_MIN : 0;
                } else {
                    r->i = (op == TOK_SLASH) ? (x.i / y.i) : (x.i % y.i);
                }
            } else {
                r->u = (op == TOK_SLASH) ? (a / b) : (a % b);
            }
            return true;
        case TOK_AMP: r->u = a & b; return true;
        case TOK_PIPE: r->u = a | b; return true;
        case TOK_CARET: r->u = a ^ b; return true;
        case TOK_LT: r->b = sgn ? (x.i < y.i) : (a < b); return true;
        case TOK_GT: r->b = sgn ? (x.i > y.i) : (a > b); return true;
        case TOK_LE: r->b = sgn ? (x.i <= y.i) : (a <= b); return true;
        case TOK_GE: r->b = sgn ? (x.i >= y.i) : (a >= b); return true;
        case TOK_EQ: r->b = a == b; return true;
        case TOK_NE: r->b = a != b; return true;
        default: return false;
    }
}

// shift: the right operand can have another integer kind
static scalar_val_t fold_shift(int op, type_kind_t k, scalar_val_t x, uint32_t amount) {
    scalar_val_t r;
    memset(&r, 0, sizeof(r));
    amount &= 31;
    if (op == TOK_SHL) {
        r.u = x.u << amount;
    } else if (k == TYPE_INT) {
        r.i = (x.i < 0) ? (int32_t)~(~(uint32_t)x.i >> amount) : (int32_t)((uint32_t)x.i >> amount);
    } else {
        r.u = x.u >> amount;
    }
    return r;
}

static bool const_equal(const const_val_t* a, const const_val_t* b) {
    SKCC_ASSERT(a->count == b->count);
    for (int i = 0; i < a->count; i++) {
        type_kind_t k = types_flat_kind(a->type, i);
        bool eq = false;
        switch (k) {
            case TYPE_BOOL: eq = a->v[i].b == b->v[i].b; break;
            case TYPE_FLOAT: eq = a->v[i].f == b->v[i].f; break;
            case TYPE_DOUBLE: eq = a->v[i].d == b->v[i].d; break;
            default: eq = a->v[i].u == b->v[i].u; break;
        }
        if (!eq) {
            return false;
        }
    }
    return true;
}

// --- forward declarations ---

static const type_t* check_expr(ctx_t* c, ast_node_t** pn);
static void check_stmt(ctx_t* c, ast_node_t* n);
static const type_t* declare_struct(ctx_t* c, ast_node_t* n);

// --- implicit conversions ---

// fold a constant to another basic type of the same shape
static const_val_t* convert_const(ctx_t* c, const const_val_t* cv, const type_t* to) {
    const_val_t* r = types_new_const(c->a, to);
    SKCC_ASSERT(r->count == cv->count);
    for (int i = 0; i < r->count; i++) {
        r->v[i] = types_val_convert(types_flat_kind(cv->type, i), types_flat_kind(to, i), cv->v[i]);
    }
    return r;
}

static void wrap_convert(ctx_t* c, ast_node_t** pn, const type_t* to) {
    ast_node_t* src = *pn;
    ast_node_t* n = ast_new(c->a, AST_CONVERT, src->loc);
    n->a = src;
    n->ty = to;
    n->constness = src->constness;
    if (src->cval) {
        n->cval = convert_const(c, src->cval, to);
    }
    *pn = n;
}

// convert *pn to type 'to' (implicit conversions only), what: context for the error
static bool coerce(ctx_t* c, ast_node_t** pn, const type_t* to, const char* what) {
    const type_t* from = (*pn)->ty;
    if (!from || !to) {
        return false;
    }
    if (from == to) {
        return true;
    }
    if (types_can_convert(from, to)) {
        wrap_convert(c, pn, to);
        return true;
    }
    error(c, (*pn)->loc, "can't convert '%s' to '%s' in %s", tname(c, from), tname(c, to), what);
    return false;
}

// --- types of declarations ---

// constant array size expression, -1 on error
static int array_size(ctx_t* c, ast_node_t** pn) {
    const type_t* t = check_expr(c, pn);
    if (!t) {
        return -1;
    }
    ast_node_t* n = *pn;
    // a specialization constant gives its default value (sokol_gfx has no specialization)
    int64_t v = 0;
    if ((n->constness == AST_CONST_NONE) || !types_is_scalar(t) || !types_is_integer(t)) {
        error(c, n->loc, "array size must be a constant integer expression");
        return -1;
    }
    if (!const_int(n, &v)) {
        error(c, n->loc, "can't evaluate the array size");
        return -1;
    }
    if ((v <= 0) || ((t->kind == TYPE_INT) && (n->cval->v[0].i <= 0))) {
        error(c, n->loc, "array size must be greater than zero");
        return -1;
    }
    return (int)v;
}

// apply array dimensions (outer first) to a type, NULL on error
static const type_t* apply_array(ctx_t* c, const type_t* t, ast_array_t* arr) {
    if (!t) {
        return 0;
    }
    int n = arr->dims.len;
    SKCC_ASSERT(n >= 0);
    int sizes[16];
    if (n > SKCC_COUNTOF(sizes)) {
        error(c, arr->dims.items[0] ? arr->dims.items[0]->loc : c->s->root->loc, "too many array dimensions");
        return 0;
    }
    for (int i = 0; i < n; i++) {
        sizes[i] = 0;
        if (arr->dims.items[i]) {
            sizes[i] = array_size(c, &arr->dims.items[i]);
            if (sizes[i] < 0) {
                return 0;
            }
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        t = types_array(c->ts, t, sizes[i]);
    }
    return t;
}

// type of an ast_type_t (with type-level array dimensions)
static const type_t* resolve_type(ctx_t* c, ast_type_t* at) {
    const type_t* t = 0;
    if (at->struct_def) {
        t = declare_struct(c, at->struct_def);
    } else {
        t = types_from_name(c->ts, at->name);
        if (!t) {
            sym_t* s = lookup(c, at->name);
            if (s && (s->kind == SYM_TYPE)) {
                t = s->type;
            } else if (types_is_int64_name(at->name)) {
                error(c, at->loc, "64-bit integer types need GL_ARB_gpu_shader_int64, which is not supported");
                return 0;
            } else {
                error(c, at->loc, "unknown type '%s'", cname(c, at->name));
                return 0;
            }
        }
    }
    return apply_array(c, t, &at->array);
}

// full type of a declaration: type, then declarator dimensions as outer dimensions
static const type_t* decl_type(ctx_t* c, ast_type_t* at, ast_array_t* arr) {
    const type_t* t = resolve_type(c, at);
    return ast_is_array(arr) ? apply_array(c, t, arr) : t;
}

static bool is_interp_qual(uint32_t q) {
    return (q & (QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE | QUAL_CENTROID | QUAL_SAMPLE)) != 0;
}

#define MEMORY_QUALS (QUAL_READONLY | QUAL_WRITEONLY | QUAL_COHERENT | QUAL_VOLATILE | QUAL_RESTRICT)
#define PRECISION_QUALS (QUAL_HIGHP | QUAL_MEDIUMP | QUAL_LOWP)

static const type_t* declare_struct(ctx_t* c, ast_node_t* n) {
    if (n->ty) {
        return n->ty;   // anonymous struct shared by several declarators
    }
    if (n->member == -2) {
        return 0;       // failed before
    }
    if (n->name.len > 0) {
        check_name(c, n->name, n->loc);
    }
    type_t* t = types_new_struct(c->ts, n->name, n->list.len);
    bool ok = true;
    for (int i = 0; i < n->list.len; i++) {
        ast_node_t* m = n->list.items[i];
        if (m->type.struct_def) {
            error(c, m->type.loc, "embedded struct definitions are not supported");
            ok = false;
            continue;
        }
        if ((m->quals.flags & ~(uint32_t)PRECISION_QUALS) || (m->quals.layout.len > 0)) {
            error(c, m->loc, "struct members can only have precision qualifiers");
        }
        const type_t* mt = decl_type(c, &m->type, &m->array);
        if (!mt) {
            ok = false;
            continue;
        }
        if (mt->kind == TYPE_VOID) {
            error(c, m->loc, "struct member '%s' can't be void", cname(c, m->name));
            ok = false;
        } else if (types_contains_opaque(mt)) {
            error(c, m->loc, "opaque types in structs are not supported ('%s')", cname(c, m->name));
            ok = false;
        } else if (types_has_unsized(mt)) {
            error(c, m->loc, "struct member '%s' must have a size", cname(c, m->name));
            ok = false;
        }
        for (int k = 0; k < i; k++) {
            if (str_eq(n->list.items[k]->name, m->name)) {
                error(c, m->loc, "duplicate member '%s'", cname(c, m->name));
                ok = false;
            }
        }
        m->ty = mt;
        t->members[i].name = m->name;
        t->members[i].type = mt;
        t->members[i].decl = m;
        t->members[i].loc = m->loc;
    }
    if (!ok) {
        n->member = -2;
        return 0;
    }
    n->ty = t;
    if (n->name.len > 0) {
        sym_t* s = new_sym(c, SYM_TYPE, n->name, n->loc);
        s->type = t;
        s->decl = n;
        n->sym = s;
        declare(c, s);
    }
    return t;
}

// --- l-values ---

// variable at the root of an access chain (a.b[i].c), or NULL
static sym_t* root_sym(const ast_node_t* n) {
    while (n && ((n->kind == AST_INDEX) || (n->kind == AST_FIELD))) {
        n = n->a;
    }
    return (n && (n->kind == AST_IDENT)) ? n->sym : 0;
}

static bool check_lvalue(ctx_t* c, const ast_node_t* n, const char* what) {
    const ast_node_t* e = n;
    while ((e->kind == AST_INDEX) || (e->kind == AST_FIELD)) {
        if ((e->kind == AST_FIELD) && (e->member < 0)) {
            for (int i = 0; i < e->swizzle_len; i++) {
                for (int k = 0; k < i; k++) {
                    if (e->swizzle[i] == e->swizzle[k]) {
                        error(c, e->loc, "%s: swizzle with repeated components is not an l-value", what);
                        return false;
                    }
                }
            }
        }
        if ((e->kind == AST_FIELD) && (e->member >= 0) && e->a->ty && e->a->ty->is_block) {
            const ast_node_t* m = e->a->ty->members[e->member].decl;
            if (m->quals.flags & QUAL_READONLY) {
                error(c, e->loc, "%s: member '%s' is readonly", what, cname(c, e->name));
                return false;
            }
        }
        e = e->a;
    }
    if (e->kind != AST_IDENT) {
        error(c, n->loc, "%s needs an l-value", what);
        return false;
    }
    sym_t* s = e->sym;
    if (!s) {
        return false;
    }
    const char* problem = 0;
    switch (s->storage) {
        case STORAGE_CONST:
        case STORAGE_SPEC_CONST:
            problem = "const variable";
            break;
        case STORAGE_IN:
            problem = "input";
            break;
        case STORAGE_UNIFORM:
        case STORAGE_PUSH_CONSTANT:
            problem = "uniform";
            break;
        case STORAGE_PARAM:
            if (s->quals & QUAL_CONST) {
                problem = "const parameter";
            }
            break;
        default:
            break;
    }
    if (!problem && (s->quals & QUAL_READONLY)) {
        problem = "readonly variable";
    }
    if (problem) {
        error(c, n->loc, "%s: can't write to %s '%s'", what, problem, cname(c, s->name));
        return false;
    }
    if (types_contains_opaque(n->ty)) {
        error(c, n->loc, "%s: opaque types can't be written", what);
        return false;
    }
    return true;
}

// --- operators ---

static const char* op_text(int op) {
    return tok_kind_name((tok_kind_t)op);
}

// make the scalar kinds of two basic operands equal by an implicit conversion
static bool unify_base(ctx_t* c, ast_node_t** pa, ast_node_t** pb) {
    const type_t* ta = (*pa)->ty;
    const type_t* tb = (*pb)->ty;
    type_kind_t ka = types_base(ta);
    type_kind_t kb = types_base(tb);
    if (ka == kb) {
        return true;
    }
    const type_t* a2 = types_with_base(c->ts, ta, kb);
    if (types_can_convert(ta, a2)) {
        wrap_convert(c, pa, a2);
        return true;
    }
    const type_t* b2 = types_with_base(c->ts, tb, ka);
    if (types_can_convert(tb, b2)) {
        wrap_convert(c, pb, b2);
        return true;
    }
    return false;
}

static bool is_scalar_or_vector(const type_t* t) {
    return types_is_scalar(t) || types_is_vector(t);
}

// result type of a binary operator, inserts conversions; NULL on error
static const type_t* binary_type(ctx_t* c, int op, ast_node_t** pa, ast_node_t** pb, src_loc_t loc) {
    const type_t* ta = (*pa)->ty;
    const type_t* tb = (*pb)->ty;
    const type_t* tbool = types_scalar(c->ts, TYPE_BOOL);
    const type_t* r = 0;
    switch (op) {
        case TOK_AND:
        case TOK_OR:
        case TOK_XOR:
            if ((ta == tbool) && (tb == tbool)) {
                r = tbool;
            }
            break;
        case TOK_EQ:
        case TOK_NE:
            if (types_is_basic(ta) && types_is_basic(tb) && !unify_base(c, pa, pb)) {
                break;
            }
            if (((*pa)->ty == (*pb)->ty) && !types_contains_opaque(ta) && (ta->kind != TYPE_VOID) && !types_has_unsized(ta)) {
                r = tbool;
            }
            break;
        case TOK_LT:
        case TOK_GT:
        case TOK_LE:
        case TOK_GE:
            if (types_is_scalar(ta) && types_is_scalar(tb) && types_is_numeric(ta) && types_is_numeric(tb) && unify_base(c, pa, pb)) {
                r = tbool;
            }
            break;
        case TOK_SHL:
        case TOK_SHR:
            if (types_is_integer(ta) && types_is_integer(tb)) {
                if (types_is_scalar(tb) || (types_is_vector(ta) && (ta->count == tb->count))) {
                    r = ta;
                }
            }
            break;
        case TOK_AMP:
        case TOK_PIPE:
        case TOK_CARET:
        case TOK_PERCENT:
            if (types_is_integer(ta) && types_is_integer(tb) && unify_base(c, pa, pb)) {
                ta = (*pa)->ty;
                tb = (*pb)->ty;
                if (types_is_scalar(ta)) {
                    r = tb;
                } else if (types_is_scalar(tb) || (ta == tb)) {
                    r = ta;
                }
            }
            break;
        case TOK_PLUS:
        case TOK_MINUS:
        case TOK_STAR:
        case TOK_SLASH:
            if (!types_is_numeric(ta) || !types_is_numeric(tb) || !unify_base(c, pa, pb)) {
                break;
            }
            ta = (*pa)->ty;
            tb = (*pb)->ty;
            if (types_is_scalar(ta)) {
                r = tb;
            } else if (types_is_scalar(tb)) {
                r = ta;
            } else if (types_is_vector(ta) && types_is_vector(tb)) {
                r = (ta == tb) ? ta : 0;
            } else if (types_is_matrix(ta) && types_is_matrix(tb)) {
                if (op == TOK_STAR) {
                    if (types_cols(ta) == types_rows(tb)) {
                        r = types_matrix(c->ts, types_base(ta), types_cols(tb), types_rows(ta));
                    }
                } else {
                    r = (ta == tb) ? ta : 0;
                }
            } else if (op == TOK_STAR) {
                if (types_is_vector(ta) && (ta->count == types_rows(tb))) {
                    r = types_vector(c->ts, types_base(ta), types_cols(tb));
                } else if (types_is_vector(tb) && (tb->count == types_cols(ta))) {
                    r = types_vector(c->ts, types_base(tb), types_rows(ta));
                }
            }
            break;
        default:
            SKCC_ASSERT_UNREACHABLE();
            break;
    }
    if (!r) {
        error(c, loc, "invalid operands to '%s': '%s' and '%s'", op_text(op), tname(c, ta), tname(c, tb));
    }
    return r;
}

static void fold_binary(ctx_t* c, ast_node_t* n, int op, const ast_node_t* a, const ast_node_t* b) {
    const const_val_t* x = a->cval;
    const const_val_t* y = b->cval;
    if (!x || !y) {
        return;
    }
    const type_t* r = n->ty;
    const type_t* ta = a->ty;
    const type_t* tb = b->ty;
    if ((op == TOK_EQ) || (op == TOK_NE)) {
        bool eq = const_equal(x, y);
        scalar_val_t v;
        v.b = (op == TOK_EQ) ? eq : !eq;
        set_const(n, scalar_const(c, TYPE_BOOL, v));
        return;
    }
    const_val_t* cv = types_new_const(c->a, r);
    if ((op == TOK_STAR) && !types_is_scalar(ta) && !types_is_scalar(tb) && (types_is_matrix(ta) || types_is_matrix(tb))) {
        // linear algebra: result[col][row] = sum_k a[k][row] * b[col][k]
        type_kind_t k = types_base(r);
        int a_rows = types_rows(ta), a_cols = types_cols(ta);
        int b_cols = types_cols(tb);
        if (types_is_vector(ta)) {
            // row vector * matrix: r[col] = sum_k a[k] * b[col][k]
            for (int col = 0; col < r->count; col++) {
                double s = 0.0;
                for (int i = 0; i < a_rows; i++) {
                    s += types_val_as_double(k, x->v[i]) * types_val_as_double(k, y->v[col * types_rows(tb) + i]);
                }
                cv->v[col] = from_double(k, s);
            }
        } else {
            int r_cols = types_is_vector(tb) ? 1 : b_cols;
            int b_rows = types_is_vector(tb) ? tb->count : types_rows(tb);
            for (int col = 0; col < r_cols; col++) {
                for (int row = 0; row < a_rows; row++) {
                    double s = 0.0;
                    for (int i = 0; i < a_cols; i++) {
                        s += types_val_as_double(k, x->v[i * a_rows + row]) * types_val_as_double(k, y->v[col * b_rows + i]);
                    }
                    cv->v[col * a_rows + row] = from_double(k, s);
                }
            }
        }
        set_const(n, cv);
        return;
    }
    type_kind_t k = types_base(ta);
    for (int i = 0; i < cv->count; i++) {
        scalar_val_t xv = x->v[(x->count == 1) ? 0 : i];
        scalar_val_t yv = y->v[(y->count == 1) ? 0 : i];
        if ((op == TOK_SHL) || (op == TOK_SHR)) {
            cv->v[i] = fold_shift(op, k, xv, yv.u);
        } else if (!fold_scalar_op(op, k, xv, yv, &cv->v[i])) {
            return;
        }
    }
    set_const(n, cv);
}

static const type_t* check_unary(ctx_t* c, ast_node_t* n) {
    const type_t* t = check_expr(c, &n->a);
    if (!t) {
        return 0;
    }
    int op = n->op;
    bool ok = false;
    switch (op) {
        case TOK_PLUS:
        case TOK_MINUS:
            ok = types_is_numeric(t);
            break;
        case TOK_NOT:
            ok = (t == types_scalar(c->ts, TYPE_BOOL));
            break;
        case TOK_TILDE:
            ok = types_is_integer(t);
            break;
        case TOK_INC:
        case TOK_DEC:
            ok = types_is_numeric(t);
            if (ok && !check_lvalue(c, n->a, (op == TOK_INC) ? "'++'" : "'--'")) {
                return 0;
            }
            break;
        default:
            SKCC_ASSERT_UNREACHABLE();
            break;
    }
    if (!ok) {
        error(c, n->loc, "invalid operand to '%s': '%s'", op_text(op), tname(c, t));
        return 0;
    }
    n->ty = t;
    if ((n->kind == AST_UNARY) && (op != TOK_INC) && (op != TOK_DEC)) {
        n->constness = n->a->constness;
        if (n->a->cval) {
            const_val_t* cv = types_new_const(c->a, t);
            type_kind_t k = types_base(t);
            for (int i = 0; i < cv->count; i++) {
                scalar_val_t v = n->a->cval->v[i];
                switch (op) {
                    case TOK_PLUS: cv->v[i] = v; break;
                    case TOK_MINUS:
                        if (k == TYPE_FLOAT) {
                            cv->v[i].f = -v.f;
                        } else if (k == TYPE_DOUBLE) {
                            cv->v[i].d = -v.d;
                        } else {
                            cv->v[i].u = 0u - v.u;
                        }
                        break;
                    case TOK_NOT: cv->v[i].b = !v.b; break;
                    default: cv->v[i].u = ~v.u; break;
                }
            }
            set_const(n, cv);
        }
    }
    return t;
}

static const type_t* check_binary(ctx_t* c, ast_node_t* n) {
    const type_t* ta = check_expr(c, &n->a);
    const type_t* tb = check_expr(c, &n->b);
    if (!ta || !tb) {
        return 0;
    }
    const type_t* r = binary_type(c, n->op, &n->a, &n->b, n->loc);
    if (!r) {
        return 0;
    }
    n->ty = r;
    n->constness = min_constness(n->a->constness, n->b->constness);
    if (n->constness != AST_CONST_NONE) {
        fold_binary(c, n, n->op, n->a, n->b);
    }
    return r;
}

static int compound_base_op(int op) {
    switch (op) {
        case TOK_PLUS_ASSIGN: return TOK_PLUS;
        case TOK_MINUS_ASSIGN: return TOK_MINUS;
        case TOK_STAR_ASSIGN: return TOK_STAR;
        case TOK_SLASH_ASSIGN: return TOK_SLASH;
        case TOK_PERCENT_ASSIGN: return TOK_PERCENT;
        case TOK_SHL_ASSIGN: return TOK_SHL;
        case TOK_SHR_ASSIGN: return TOK_SHR;
        case TOK_AMP_ASSIGN: return TOK_AMP;
        case TOK_PIPE_ASSIGN: return TOK_PIPE;
        case TOK_CARET_ASSIGN: return TOK_CARET;
        default: return 0;
    }
}

static const type_t* check_assign(ctx_t* c, ast_node_t* n) {
    const type_t* ta = check_expr(c, &n->a);
    const type_t* tb = check_expr(c, &n->b);
    if (!ta || !tb) {
        return 0;
    }
    if (!check_lvalue(c, n->a, "assignment")) {
        return 0;
    }
    if (n->op == TOK_ASSIGN) {
        if (types_has_unsized(ta)) {
            error(c, n->loc, "can't assign to an unsized array");
            return 0;
        }
        if (!coerce(c, &n->b, ta, "assignment")) {
            return 0;
        }
    } else {
        int op = compound_base_op(n->op);
        ast_node_t* lhs = n->a;
        const type_t* r = binary_type(c, op, &lhs, &n->b, n->loc);
        if (!r) {
            return 0;
        }
        if ((lhs != n->a) || (r != ta)) {
            error(c, n->loc, "invalid operands to '%s': '%s' and '%s'", op_text(n->op), tname(c, ta), tname(c, tb));
            return 0;
        }
    }
    n->ty = ta;
    return ta;
}

static const type_t* check_ternary(ctx_t* c, ast_node_t* n) {
    const type_t* tc = check_expr(c, &n->a);
    const type_t* tb = check_expr(c, &n->b);
    const type_t* tx = check_expr(c, &n->c);
    if (!tc || !tb || !tx) {
        return 0;
    }
    if (tc != types_scalar(c->ts, TYPE_BOOL)) {
        error(c, n->a->loc, "condition of '?:' must be a bool, not '%s'", tname(c, tc));
        return 0;
    }
    if (types_is_basic(tb) && types_is_basic(tx)) {
        unify_base(c, &n->b, &n->c);
    }
    if (n->b->ty != n->c->ty) {
        error(c, n->loc, "the two results of '?:' have different types: '%s' and '%s'", tname(c, n->b->ty), tname(c, n->c->ty));
        return 0;
    }
    if (types_contains_opaque(n->b->ty) || types_has_unsized(n->b->ty)) {
        error(c, n->loc, "'?:' can't select '%s' values", tname(c, n->b->ty));
        return 0;
    }
    n->ty = n->b->ty;
    n->constness = min_constness(n->a->constness, min_constness(n->b->constness, n->c->constness));
    if ((n->constness != AST_CONST_NONE) && n->a->cval && n->b->cval && n->c->cval) {
        n->cval = n->a->cval->v[0].b ? n->b->cval : n->c->cval;
    }
    return n->ty;
}

// --- access: index, field, swizzle, length() ---

static const type_t* check_index(ctx_t* c, ast_node_t* n) {
    const type_t* ta = check_expr(c, &n->a);
    const type_t* ti = check_expr(c, &n->b);
    if (!ta || !ti) {
        return 0;
    }
    if ((ta->kind != TYPE_ARRAY) && (ta->kind != TYPE_VECTOR) && (ta->kind != TYPE_MATRIX)) {
        error(c, n->loc, "'[]' needs an array, vector or matrix, not '%s'", tname(c, ta));
        return 0;
    }
    if (!types_is_scalar(ti) || !types_is_integer(ti)) {
        error(c, n->b->loc, "index must be an int or uint scalar, not '%s'", tname(c, ti));
        return 0;
    }
    int size = (ta->kind == TYPE_ARRAY) ? ta->count : ta->count;
    int64_t idx = -1;
    bool const_idx = (n->b->constness != AST_CONST_NONE) && const_int(n->b, &idx);
    if (const_idx) {
        if ((idx < 0) || ((ti->kind == TYPE_INT) && (n->b->cval->v[0].i < 0))) {
            error(c, n->b->loc, "index %d is negative", (int)idx);
            return 0;
        }
        if ((size > 0) && (idx >= size)) {
            error(c, n->b->loc, "index %d is out of range (size %d)", (int)idx, size);
            return 0;
        }
    }
    if ((ta->kind == TYPE_ARRAY) && (ta->count == 0)) {
        sym_t* s = root_sym(n->a);
        bool runtime = s && (s->storage == STORAGE_BUFFER);
        if (!runtime) {
            if (!const_idx || (n->a->kind != AST_IDENT)) {
                error(c, n->loc, "an implicitly sized array can only be indexed with a constant");
                return 0;
            }
            if (s && (idx > s->max_index)) {
                s->max_index = (int)idx;
            }
        }
    }
    n->ty = ta->elem;
    n->constness = min_constness(n->a->constness, n->b->constness);
    if (n->a->cval && const_idx) {
        int esize = types_flat_size(ta->elem);
        const_val_t* cv = types_new_const(c->a, ta->elem);
        memcpy(cv->v, n->a->cval->v + idx * esize, sizeof(scalar_val_t) * (size_t)esize);
        set_const(n, cv);
    }
    return n->ty;
}

static int swizzle_index(char ch, int* set) {
    static const char* sets[3] = { "xyzw", "rgba", "stpq" };
    for (int s = 0; s < 3; s++) {
        for (int i = 0; i < 4; i++) {
            if (sets[s][i] == ch) {
                *set = s;
                return i;
            }
        }
    }
    return -1;
}

static const type_t* check_field(ctx_t* c, ast_node_t* n) {
    const type_t* ta = check_expr(c, &n->a);
    if (!ta) {
        return 0;
    }
    if (ta->kind == TYPE_STRUCT) {
        int flat = 0;
        for (int i = 0; i < ta->num_members; i++) {
            if (str_eq(ta->members[i].name, n->name)) {
                n->member = i;
                n->ty = ta->members[i].type;
                n->constness = n->a->constness;
                if (n->a->cval) {
                    const_val_t* cv = types_new_const(c->a, n->ty);
                    memcpy(cv->v, n->a->cval->v + flat, sizeof(scalar_val_t) * (size_t)cv->count);
                    set_const(n, cv);
                }
                return n->ty;
            }
            flat += (types_flat_size(ta->members[i].type) > 0) ? types_flat_size(ta->members[i].type) : 0;
        }
        error(c, n->loc, "'%s' has no member '%s'", tname(c, ta), cname(c, n->name));
        return 0;
    }
    if (!is_scalar_or_vector(ta)) {
        error(c, n->loc, "'.%s' needs a struct or a vector, not '%s'", cname(c, n->name), tname(c, ta));
        return 0;
    }
    int size = types_rows(ta);
    if (n->name.len > 4) {
        error(c, n->loc, "swizzle '%s' has more than 4 components", cname(c, n->name));
        return 0;
    }
    int first_set = -1;
    n->member = -1;
    for (int i = 0; i < n->name.len; i++) {
        int set = -1;
        int idx = swizzle_index(n->name.ptr[i], &set);
        if (idx < 0) {
            error(c, n->loc, "invalid swizzle '%s'", cname(c, n->name));
            return 0;
        }
        if ((first_set >= 0) && (set != first_set)) {
            error(c, n->loc, "swizzle '%s' mixes component sets", cname(c, n->name));
            return 0;
        }
        first_set = set;
        if (idx >= size) {
            error(c, n->loc, "swizzle '%s' is out of range for '%s'", cname(c, n->name), tname(c, ta));
            return 0;
        }
        n->swizzle[i] = (uint8_t)idx;
    }
    n->swizzle_len = (uint8_t)n->name.len;
    n->ty = types_vector(c->ts, types_base(ta), n->swizzle_len);
    n->constness = n->a->constness;
    if (n->a->cval) {
        const_val_t* cv = types_new_const(c->a, n->ty);
        for (int i = 0; i < n->swizzle_len; i++) {
            cv->v[i] = n->a->cval->v[n->swizzle[i]];
        }
        set_const(n, cv);
    }
    return n->ty;
}

static const type_t* check_method(ctx_t* c, ast_node_t* n) {
    const type_t* ta = check_expr(c, &n->a);
    if (!ta) {
        return 0;
    }
    if (!str_eq_cstr(n->name, "length")) {
        error(c, n->loc, "unknown method '%s' (only length() exists)", cname(c, n->name));
        return 0;
    }
    if (n->list.len > 0) {
        error(c, n->loc, "length() has no arguments");
        return 0;
    }
    n->ty = types_scalar(c->ts, TYPE_INT);
    int len = 0;
    if (ta->kind == TYPE_ARRAY) {
        if (ta->count == 0) {
            sym_t* s = root_sym(n->a);
            if (!s || (s->storage != STORAGE_BUFFER)) {
                error(c, n->loc, "length() of an implicitly sized array");
                return 0;
            }
            return n->ty;   // run-time array length
        }
        len = ta->count;
    } else if (types_is_vector(ta) || types_is_matrix(ta)) {
        len = ta->count;
    } else {
        error(c, n->loc, "length() needs an array, vector or matrix, not '%s'", tname(c, ta));
        return 0;
    }
    scalar_val_t v;
    v.i = len;
    set_const(n, scalar_const(c, TYPE_INT, v));
    return n->ty;
}

// --- function calls ---

typedef struct {
    sym_t* func;                    // user function or NULL
    const builtin_sig_t* sig;       // built-in function or NULL
    int num_params;
    const type_t* const* params;
    int ranks[BUILTIN_MAX_PARAMS > 16 ? BUILTIN_MAX_PARAMS : 16];
} cand_t;

#define MAX_CALL_ARGS (16)

static bool cand_param_out(const cand_t* cd, int i, bool* inout) {
    if (cd->func) {
        *inout = (cd->func->param_quals[i] & QUAL_INOUT) != 0;
        return (cd->func->param_quals[i] & (QUAL_OUT | QUAL_INOUT)) != 0;
    }
    *inout = (cd->sig->flags[i] & BPARAM_INOUT) != 0;
    return (cd->sig->flags[i] & (BPARAM_OUT | BPARAM_INOUT)) != 0;
}

// fills cd->ranks, false when the arguments don't match
static bool match_cand(cand_t* cd, ast_node_t** args, int num_args) {
    if (cd->num_params != num_args) {
        return false;
    }
    for (int i = 0; i < num_args; i++) {
        const type_t* at = args[i]->ty;
        const type_t* pt = cd->params[i];
        bool inout = false;
        bool out = cand_param_out(cd, i, &inout);
        int r = inout ? ((at == pt) ? 0 : -1) : out ? types_conversion_rank(pt, at) : types_conversion_rank(at, pt);
        if (r < 0) {
            return false;
        }
        cd->ranks[i] = r;
    }
    return true;
}

// conversion rank a is better than b (GLSL 4.50 section 6.1)
static bool rank_better(int a, int b) {
    return ((a == 0) && (b > 0)) || ((a == 1) && (b > 1)) || ((a == 2) && (b == 4));
}

static bool cand_better(const cand_t* a, const cand_t* b, int n) {
    bool better = false;
    for (int i = 0; i < n; i++) {
        if (rank_better(b->ranks[i], a->ranks[i])) {
            return false;
        }
        better |= rank_better(a->ranks[i], b->ranks[i]);
    }
    return better;
}

// index of the selected candidate, -1 no match, -2 ambiguous
static int select_cand(cand_t* cands, int num, ast_node_t** args, int num_args) {
    int matches[256];
    int num_matches = 0;
    for (int i = 0; (i < num) && (num_matches < SKCC_COUNTOF(matches)); i++) {
        if (match_cand(&cands[i], args, num_args)) {
            matches[num_matches++] = i;
        }
    }
    if (num_matches == 0) {
        return -1;
    }
    for (int m = 0; m < num_matches; m++) {
        bool exact = true;
        for (int i = 0; i < num_args; i++) {
            exact &= (cands[matches[m]].ranks[i] == 0);
        }
        if (exact) {
            return matches[m];
        }
    }
    for (int m = 0; m < num_matches; m++) {
        bool best = true;
        for (int o = 0; o < num_matches; o++) {
            if ((o != m) && !cand_better(&cands[matches[m]], &cands[matches[o]], num_args)) {
                best = false;
                break;
            }
        }
        if (best) {
            return matches[m];
        }
    }
    return -2;
}

static str_t call_desc(ctx_t* c, str_t name, ast_node_t** args, int num_args) {
    strbuf_t sb;
    sb_init(&sb, c->a);
    sb_put(&sb, name);
    sb_putc(&sb, '(');
    for (int i = 0; i < num_args; i++) {
        sb_puts(&sb, (i > 0) ? ", " : "");
        types_put_name(&sb, args[i]->ty);
    }
    sb_putc(&sb, ')');
    return sb_str(&sb);
}

// built-ins that are not constant expressions with constant arguments
static bool builtin_is_pure(builtin_fn_t fn) {
    return (fn < BI_TEXTURESIZE) && (fn != BI_MODF) && (fn != BI_FREXP) && (fn != BI_UADDCARRY) &&
        (fn != BI_USUBBORROW) && (fn != BI_UMULEXTENDED) && (fn != BI_IMULEXTENDED);
}

static double fold_math1(builtin_fn_t fn, double x, bool* ok) {
    switch (fn) {
        case BI_RADIANS: return x * (3.14159265358979323846 / 180.0);
        case BI_DEGREES: return x * (180.0 / 3.14159265358979323846);
        case BI_SIN: return sin(x);
        case BI_COS: return cos(x);
        case BI_TAN: return tan(x);
        case BI_ASIN: return asin(x);
        case BI_ACOS: return acos(x);
        case BI_ATAN: return atan(x);
        case BI_SINH: return sinh(x);
        case BI_COSH: return cosh(x);
        case BI_TANH: return tanh(x);
        case BI_ASINH: return asinh(x);
        case BI_ACOSH: return acosh(x);
        case BI_ATANH: return atanh(x);
        case BI_EXP: return exp(x);
        case BI_LOG: return log(x);
        case BI_EXP2: return exp2(x);
        case BI_LOG2: return log2(x);
        case BI_SQRT: return sqrt(x);
        case BI_INVERSESQRT: return 1.0 / sqrt(x);
        case BI_ABS: return fabs(x);
        case BI_SIGN: return (x > 0.0) ? 1.0 : (x < 0.0) ? -1.0 : 0.0;
        case BI_FLOOR: return floor(x);
        case BI_TRUNC: return trunc(x);
        case BI_ROUND: return round(x);
        case BI_ROUNDEVEN: {
            double r = rint(x);     // default rounding mode: to nearest even
            return r;
        }
        case BI_CEIL: return ceil(x);
        case BI_FRACT: return x - floor(x);
        default: *ok = false; return 0.0;
    }
}

// fold component-wise math built-ins, NULL when not folded
static const_val_t* fold_builtin(ctx_t* c, builtin_fn_t fn, const type_t* ret, ast_node_t** args, int n) {
    for (int i = 0; i < n; i++) {
        if (!args[i]->cval || !types_is_basic(args[i]->ty)) {
            return 0;
        }
    }
    if (!types_is_basic(ret) || types_is_matrix(ret)) {
        return 0;
    }
    type_kind_t k = types_base(ret);
    const_val_t* cv = types_new_const(c->a, ret);
    type_kind_t ak = types_base(args[0]->ty);
    if ((fn == BI_DOT) || (fn == BI_LENGTH) || (fn == BI_DISTANCE) || (fn == BI_NORMALIZE) || (fn == BI_CROSS)) {
        const const_val_t* x = args[0]->cval;
        const const_val_t* y = (n > 1) ? args[1]->cval : 0;
        int m = x->count;
        double s = 0.0;
        for (int i = 0; i < m; i++) {
            double xv = types_val_as_double(ak, x->v[i]);
            double yv = y ? types_val_as_double(ak, y->v[i]) : 0.0;
            s += (fn == BI_DOT) ? xv * yv : (fn == BI_DISTANCE) ? (xv - yv) * (xv - yv) : xv * xv;
        }
        if (fn == BI_DOT) {
            cv->v[0] = from_double(k, s);
        } else if ((fn == BI_LENGTH) || (fn == BI_DISTANCE)) {
            cv->v[0] = from_double(k, sqrt(s));
        } else if (fn == BI_NORMALIZE) {
            for (int i = 0; i < m; i++) {
                cv->v[i] = from_double(k, types_val_as_double(ak, x->v[i]) / sqrt(s));
            }
        } else {
            SKCC_ASSERT(y);
            double a[3], b[3];
            for (int i = 0; i < 3; i++) {
                a[i] = types_val_as_double(ak, x->v[i]);
                b[i] = types_val_as_double(ak, y->v[i]);
            }
            cv->v[0] = from_double(k, a[1] * b[2] - a[2] * b[1]);
            cv->v[1] = from_double(k, a[2] * b[0] - a[0] * b[2]);
            cv->v[2] = from_double(k, a[0] * b[1] - a[1] * b[0]);
        }
        return cv;
    }
    for (int i = 0; i < n; i++) {
        if (types_base(args[i]->ty) == TYPE_BOOL) {
            return 0;   // mix() with a bool selector, relational functions
        }
    }
    for (int i = 0; i < cv->count; i++) {
        double v[3] = { 0.0, 0.0, 0.0 };
        for (int a = 0; a < n; a++) {
            const const_val_t* x = args[a]->cval;
            v[a] = types_val_as_double(types_base(args[a]->ty), x->v[(x->count == 1) ? 0 : i]);
        }
        bool ok = true;
        double r = 0.0;
        switch (fn) {
            case BI_ATAN: r = (n == 2) ? atan2(v[0], v[1]) : atan(v[0]); break;
            case BI_POW: r = pow(v[0], v[1]); break;
            case BI_MOD: r = v[0] - v[1] * floor(v[0] / v[1]); break;
            case BI_MIN: r = (v[1] < v[0]) ? v[1] : v[0]; break;
            case BI_MAX: r = (v[0] < v[1]) ? v[1] : v[0]; break;
            case BI_CLAMP: r = (v[0] < v[1]) ? v[1] : (v[0] > v[2]) ? v[2] : v[0]; break;
            case BI_MIX: r = v[0] * (1.0 - v[2]) + v[1] * v[2]; break;
            case BI_STEP: r = (v[1] < v[0]) ? 0.0 : 1.0; break;
            case BI_SMOOTHSTEP: {
                double t = (v[2] - v[0]) / (v[1] - v[0]);
                t = (t < 0.0) ? 0.0 : (t > 1.0) ? 1.0 : t;
                r = t * t * (3.0 - 2.0 * t);
                break;
            }
            default:
                if (n != 1) {
                    return 0;
                }
                r = fold_math1(fn, v[0], &ok);
                break;
        }
        if (!ok) {
            return 0;
        }
        if (is_float_kind(k)) {
            cv->v[i] = from_double(k, r);
        } else if (k == TYPE_INT) {
            cv->v[i].i = (int32_t)r;
        } else if (k == TYPE_UINT) {
            cv->v[i].u = (uint32_t)r;
        } else {
            return 0;
        }
    }
    return cv;
}

// collect user functions with a name (global scope)
static int user_funcs(ctx_t* c, str_t name, sym_t** out, int max) {
    int n = 0;
    int end = (c->scopes.len > 1) ? c->scopes.items[1] : c->names.len;
    for (int i = 0; (i < end) && (n < max); i++) {
        sym_t* s = c->names.items[i].sym;
        if ((s->kind == SYM_FUNC) && str_eq(s->name, name)) {
            out[n++] = s;
        }
    }
    return n;
}

static void add_unique(arena_t* a, sym_list_t* l, sym_t* s) {
    for (int i = 0; i < l->len; i++) {
        if (l->items[i] == s) {
            return;
        }
    }
    arr_push(a, l, s);
}

static void add_call(ctx_t* c, sym_t* callee, src_loc_t loc) {
    if (!callee->used) {
        callee->call_loc = loc;
    }
    callee->used = true;
    add_unique(c->a, c->func ? &c->func->calls : &c->global_calls, callee);
}

static const type_t* check_builtin_args(ctx_t* c, ast_node_t* n, const builtin_sig_t* sig) {
    builtin_fn_t fn = sig->fn;
    ast_node_t* a0 = (n->list.len > 0) ? n->list.items[0] : 0;
    if ((fn >= BI_ATOMICADD) && (fn <= BI_ATOMICCOMPSWAP)) {
        SKCC_ASSERT(a0);
        sym_t* s = root_sym(a0);
        if (!s || ((s->storage != STORAGE_BUFFER) && (s->storage != STORAGE_SHARED))) {
            error(c, a0->loc, "first argument of '%s' must be a buffer or shared variable", builtins_fn_name(fn));
            return 0;
        }
    }
    if ((fn >= BI_INTERPOLATEATCENTROID) && (fn <= BI_INTERPOLATEATOFFSET)) {
        SKCC_ASSERT(a0);
        sym_t* s = root_sym(a0);
        if (!s || (s->storage != STORAGE_IN) || s->builtin) {
            error(c, a0->loc, "first argument of '%s' must be a fragment shader input", builtins_fn_name(fn));
            return 0;
        }
    }
    for (int i = 0; i < sig->num_params; i++) {
        ast_node_t* arg = n->list.items[i];
        if ((sig->flags[i] & BPARAM_CONST) && (arg->constness == AST_CONST_NONE)) {
            error(c, arg->loc, "argument %d of '%s' must be a constant expression", i + 1, builtins_fn_name(fn));
            return 0;
        }
        bool gather = (fn >= BI_TEXTUREGATHER) && (fn <= BI_TEXTUREGATHEROFFSETS);
        if (gather && (sig->flags[i] & BPARAM_CONST) && (sig->params[i] == types_scalar(c->ts, TYPE_INT))) {
            int64_t comp = 0;
            if (const_int(arg, &comp) && ((comp < 0) || (comp > 3))) {
                error(c, arg->loc, "component argument of '%s' must be 0, 1, 2 or 3", builtins_fn_name(fn));
                return 0;
            }
        }
    }
    return sig->ret;
}

static bool has_format(const ast_quals_t* q);

static const type_t* check_call(ctx_t* c, ast_node_t* n) {
    bool ok = true;
    for (int i = 0; i < n->list.len; i++) {
        ok &= (check_expr(c, &n->list.items[i]) != 0);
    }
    if (!ok) {
        return 0;
    }
    int num_args = n->list.len;
    if (num_args > MAX_CALL_ARGS) {
        error(c, n->loc, "too many arguments in call to '%s'", cname(c, n->name));
        return 0;
    }
    for (int i = 0; i < num_args; i++) {
        const type_t* t = n->list.items[i]->ty;
        if (t->kind == TYPE_VOID) {
            error(c, n->list.items[i]->loc, "void value as function argument");
            return 0;
        }
    }
    sym_t* named = lookup(c, n->name);
    if (named && (named->kind != SYM_FUNC)) {
        error(c, n->loc, "'%s' is not a function", cname(c, n->name));
        return 0;
    }
    sym_t* funcs[64];
    int num_funcs = user_funcs(c, n->name, funcs, SKCC_COUNTOF(funcs));
    const builtin_sig_arr_t* sigs = builtins_lookup(&c->s->builtins, n->name);
    if ((num_funcs == 0) && !sigs) {
        error(c, n->loc, "no function '%s'", cname(c, n->name));
        return 0;
    }
    int max = num_funcs + (sigs ? sigs->len : 0);
    cand_t* cands = ARENA_NEW_N(c->a, cand_t, max);
    ast_node_t** args = n->list.items;
    int sel = -1;
    // first the forms of this stage, then all forms for a better error
    for (int pass = 0; pass < 2; pass++) {
        int num = 0;
        for (int i = 0; i < num_funcs; i++) {
            cand_t* cd = &cands[num++];
            memset(cd, 0, sizeof(*cd));
            cd->func = funcs[i];
            cd->num_params = funcs[i]->num_params;
            cd->params = funcs[i]->params;
        }
        for (int i = 0; sigs && (i < sigs->len); i++) {
            const builtin_sig_t* sg = &sigs->items[i];
            if ((pass == 0) && !(sg->stages & STAGE_BIT(c->s->stage))) {
                continue;
            }
            cand_t* cd = &cands[num++];
            memset(cd, 0, sizeof(*cd));
            cd->sig = sg;
            cd->num_params = sg->num_params;
            cd->params = sg->params;
        }
        sel = select_cand(cands, num, args, num_args);
        if (sel >= 0) {
            if (pass == 1) {
                error(c, n->loc, "'%s' is not available in %s shaders", call_desc(c, n->name, args, num_args).ptr, stage_name(c->s->stage));
                return 0;
            }
            break;
        }
        if (sel == -2) {
            error(c, n->loc, "ambiguous call to '%s'", call_desc(c, n->name, args, num_args).ptr);
            return 0;
        }
    }
    if (sel < 0) {
        error(c, n->loc, "no matching overload for '%s'", call_desc(c, n->name, args, num_args).ptr);
        return 0;
    }
    cand_t* cd = &cands[sel];
    for (int i = 0; i < num_args; i++) {
        bool inout = false;
        if (cand_param_out(cd, i, &inout)) {
            if (!check_lvalue(c, args[i], inout ? "inout argument" : "out argument")) {
                return 0;
            }
        } else {
            coerce(c, &args[i], cd->params[i], "argument");
        }
    }
    if (cd->func) {
        for (int i = 0; i < num_args; i++) {
            if ((args[i]->kind == AST_CTOR) && types_is_opaque(args[i]->ty)) {
                error(c, args[i]->loc, "sampler constructor must appear at point of use");
                return 0;
            }
            // parameters have no image format: the SPIR-V image types would differ
            const type_t* at = args[i]->ty;
            while (at->kind == TYPE_ARRAY) {
                at = at->elem;
            }
            if (at->kind == TYPE_IMAGE) {
                const ast_node_t* root = args[i];
                while (root->kind == AST_INDEX) {
                    root = root->a;
                }
                if ((root->kind == AST_IDENT) && root->sym && root->sym->decl && has_format(&root->sym->decl->quals)) {
                    error(c, args[i]->loc, "image with a format qualifier can't be a function argument");
                    return 0;
                }
            }
        }
        n->sym = cd->func;
        n->ty = cd->func->type;
        add_call(c, cd->func, n->loc);
        return n->ty;
    }
    n->bsig = cd->sig;
    n->ty = check_builtin_args(c, n, cd->sig);
    if (!n->ty) {
        return 0;
    }
    if (builtin_is_pure(cd->sig->fn)) {
        uint8_t k = AST_CONST_FULL;
        for (int i = 0; i < num_args; i++) {
            k = min_constness(k, args[i]->constness);
        }
        n->constness = k;
        if (k != AST_CONST_NONE) {
            n->cval = fold_builtin(c, cd->sig->fn, n->ty, args, num_args);
        }
    }
    return n->ty;
}

// --- constructors ---

// flat scalars of a basic constant argument at index i, converted to kind k
static scalar_val_t arg_comp(const ast_node_t* arg, int i, type_kind_t k) {
    return types_val_convert(types_base(arg->ty), k, arg->cval->v[i]);
}

static void fold_ctor(ctx_t* c, ast_node_t* n, bool composite) {
    const type_t* t = n->ty;
    for (int i = 0; i < n->list.len; i++) {
        if (!n->list.items[i]->cval) {
            return;
        }
    }
    const_val_t* cv = types_new_const(c->a, t);
    if (composite) {
        // arrays, structs, initializer lists: arguments already have the element types
        int pos = 0;
        for (int i = 0; i < n->list.len; i++) {
            const const_val_t* a = n->list.items[i]->cval;
            memcpy(cv->v + pos, a->v, sizeof(scalar_val_t) * (size_t)a->count);
            pos += a->count;
        }
        SKCC_ASSERT(pos == cv->count);
        set_const(n, cv);
        return;
    }
    type_kind_t k = types_base(t);
    const ast_node_t* a0 = n->list.items[0];
    if ((n->list.len == 1) && types_is_scalar(a0->ty) && !types_is_scalar(t)) {
        scalar_val_t v = arg_comp(a0, 0, k);
        if (types_is_matrix(t)) {
            // diagonal matrix
            scalar_val_t zero = types_val_convert(TYPE_INT, k, (scalar_val_t){ .i = 0 });
            int rows = types_rows(t);
            for (int i = 0; i < cv->count; i++) {
                cv->v[i] = ((i / rows) == (i % rows)) ? v : zero;
            }
        } else {
            for (int i = 0; i < cv->count; i++) {
                cv->v[i] = v;
            }
        }
    } else if ((n->list.len == 1) && types_is_matrix(a0->ty) && types_is_matrix(t)) {
        // matrix from matrix: copy the overlap, identity elsewhere
        int rows = types_rows(t), src_rows = types_rows(a0->ty), src_cols = types_cols(a0->ty);
        for (int i = 0; i < cv->count; i++) {
            int col = i / rows, row = i % rows;
            if ((col < src_cols) && (row < src_rows)) {
                cv->v[i] = arg_comp(a0, col * src_rows + row, k);
            } else {
                cv->v[i] = types_val_convert(TYPE_INT, k, (scalar_val_t){ .i = (col == row) ? 1 : 0 });
            }
        }
    } else {
        int pos = 0;
        for (int i = 0; (i < n->list.len) && (pos < cv->count); i++) {
            const ast_node_t* a = n->list.items[i];
            for (int k2 = 0; (k2 < types_components(a->ty)) && (pos < cv->count); k2++) {
                cv->v[pos++] = arg_comp(a, k2, k);
            }
        }
    }
    set_const(n, cv);
}

static bool same_sampled_dims(const type_t* a, const type_t* b) {
    return (a->elem == b->elem) && (a->dim == b->dim) && (a->arrayed == b->arrayed) && (a->ms == b->ms);
}

static const type_t* check_ctor(ctx_t* c, ast_node_t* n) {
    const type_t* t = resolve_type(c, &n->type);
    bool ok = (t != 0);
    for (int i = 0; i < n->list.len; i++) {
        ok &= (check_expr(c, &n->list.items[i]) != 0);
    }
    if (!ok) {
        return 0;
    }
    int nargs = n->list.len;
    ast_node_t** args = n->list.items;
    const char* tn = tname(c, t);
    if (nargs == 0) {
        error(c, n->loc, "constructor '%s' needs arguments", tn);
        return 0;
    }
    for (int i = 0; i < nargs; i++) {
        if (args[i]->ty->kind == TYPE_VOID) {
            error(c, args[i]->loc, "void value in constructor '%s'", tn);
            return 0;
        }
    }
    uint8_t k = AST_CONST_FULL;
    for (int i = 0; i < nargs; i++) {
        k = min_constness(k, args[i]->constness);
    }
    if (t->kind == TYPE_SAMPLED) {
        if ((nargs != 2) || (args[0]->ty->kind != TYPE_TEXTURE) || (args[1]->ty->kind != TYPE_SAMPLER) || !same_sampled_dims(t, args[0]->ty)) {
            error(c, n->loc, "constructor '%s' needs a matching texture and a sampler", tn);
            return 0;
        }
        n->ty = t;
        return t;
    }
    if (types_is_opaque(t) || (t->kind == TYPE_VOID)) {
        error(c, n->loc, "can't construct '%s'", tn);
        return 0;
    }
    if (t->kind == TYPE_ARRAY) {
        if (t->count == 0) {
            t = types_array(c->ts, t->elem, nargs);
        } else if (t->count != nargs) {
            error(c, n->loc, "constructor '%s' needs %d arguments, not %d", tn, t->count, nargs);
            return 0;
        }
        if (types_has_unsized(t->elem)) {
            error(c, n->loc, "array constructor elements must have a size");
            return 0;
        }
        for (int i = 0; i < nargs; i++) {
            if (!coerce(c, &args[i], t->elem, "array constructor")) {
                return 0;
            }
        }
        n->ty = t;
        n->constness = k;
        fold_ctor(c, n, true);
        return t;
    }
    if (t->kind == TYPE_STRUCT) {
        if (nargs != t->num_members) {
            error(c, n->loc, "constructor '%s' needs %d arguments, not %d", tn, t->num_members, nargs);
            return 0;
        }
        for (int i = 0; i < nargs; i++) {
            if (!coerce(c, &args[i], t->members[i].type, "struct constructor")) {
                return 0;
            }
        }
        n->ty = t;
        n->constness = k;
        fold_ctor(c, n, true);
        return t;
    }
    // scalars, vectors, matrices
    for (int i = 0; i < nargs; i++) {
        if (!types_is_basic(args[i]->ty)) {
            error(c, args[i]->loc, "constructor '%s' can't take '%s'", tn, tname(c, args[i]->ty));
            return 0;
        }
    }
    if (types_is_scalar(t)) {
        if (nargs != 1) {
            error(c, n->loc, "constructor '%s' takes one argument", tn);
            return 0;
        }
    } else if (nargs > 1) {
        int need = types_components(t);
        int have = 0;
        for (int i = 0; i < nargs; i++) {
            if (types_is_matrix(t) && types_is_matrix(args[i]->ty)) {
                error(c, args[i]->loc, "a matrix argument to a matrix constructor must be the only argument");
                return 0;
            }
            if (have >= need) {
                error(c, args[i]->loc, "too many arguments to constructor '%s'", tn);
                return 0;
            }
            have += types_components(args[i]->ty);
        }
        if (have < need) {
            error(c, n->loc, "not enough components for constructor '%s' (%d of %d)", tn, have, need);
            return 0;
        }
    } else if (!types_is_scalar(args[0]->ty) && !(types_is_matrix(t) && types_is_matrix(args[0]->ty)) &&
               (types_components(args[0]->ty) < types_components(t))) {
        error(c, n->loc, "not enough components for constructor '%s'", tn);
        return 0;
    }
    n->ty = t;
    n->constness = k;
    fold_ctor(c, n, false);
    return t;
}

// replace an initializer list with a constructor of type t
static const type_t* init_list(ctx_t* c, ast_node_t** pn, const type_t* t) {
    ast_node_t* n = *pn;
    if (n->kind != AST_INIT_LIST) {
        if (!check_expr(c, pn)) {
            return 0;
        }
        return coerce(c, pn, t, "initializer") ? t : 0;
    }
    int len = n->list.len;
    const type_t* elem = 0;
    int count = 0;
    switch (t->kind) {
        case TYPE_ARRAY:
            if (t->count == 0) {
                t = types_array(c->ts, t->elem, len);
            }
            elem = t->elem;
            count = t->count;
            break;
        case TYPE_VECTOR:
        case TYPE_MATRIX:
            elem = t->elem;
            count = t->count;
            break;
        case TYPE_STRUCT:
            count = t->num_members;
            break;
        default:
            error(c, n->loc, "an initializer list can't initialize '%s'", tname(c, t));
            return 0;
    }
    if (len != count) {
        error(c, n->loc, "initializer list for '%s' needs %d elements, not %d", tname(c, t), count, len);
        return 0;
    }
    uint8_t k = AST_CONST_FULL;
    for (int i = 0; i < len; i++) {
        const type_t* et = (t->kind == TYPE_STRUCT) ? t->members[i].type : elem;
        if (!init_list(c, &n->list.items[i], et)) {
            return 0;
        }
        k = min_constness(k, n->list.items[i]->constness);
    }
    n->kind = AST_CTOR;
    n->ty = t;
    n->constness = k;
    fold_ctor(c, n, true);
    return t;
}

// --- expressions ---

static const type_t* check_literal(ctx_t* c, ast_node_t* n) {
    scalar_val_t v;
    memset(&v, 0, sizeof(v));
    type_kind_t k = TYPE_INT;
    switch (n->kind) {
        case AST_INT_LIT:
        case AST_UINT_LIT:
            if (!parse_int_lit(c, n, &v.u)) {
                return 0;
            }
            k = (n->kind == AST_UINT_LIT) ? TYPE_UINT : TYPE_INT;
            break;
        case AST_FLOAT_LIT: {
            str_t t = n->text;
            k = TYPE_FLOAT;
            if ((t.len >= 2) && ((t.ptr[t.len - 1] | 32) == 'f') && ((t.ptr[t.len - 2] | 32) == 'l')) {
                k = TYPE_DOUBLE;
                t.len -= 2;
            } else if ((t.len >= 1) && ((t.ptr[t.len - 1] | 32) == 'f')) {
                t.len -= 1;
            }
            double d = strtod(str_cstr(c->a, t), 0);
            v = from_double(k, d);
            break;
        }
        default:
            k = TYPE_BOOL;
            v.b = str_eq_cstr(n->text, "true");
            break;
    }
    n->ty = types_scalar(c->ts, k);
    set_const(n, scalar_const(c, k, v));
    return n->ty;
}

static const type_t* check_ident(ctx_t* c, ast_node_t* n) {
    sym_t* s = lookup(c, n->name);
    if (!s) {
        s = builtin_sym(c, n->name);
    }
    if (!s) {
        error(c, n->loc, "undeclared identifier '%s'", cname(c, n->name));
        return 0;
    }
    if (s->kind == SYM_FUNC) {
        error(c, n->loc, "'%s' is a function, not a variable", cname(c, n->name));
        return 0;
    }
    if (s->kind == SYM_TYPE) {
        error(c, n->loc, "'%s' is a type, not a variable", cname(c, n->name));
        return 0;
    }
    if (!s->type) {
        return 0;   // declaration with an error
    }
    if (s->builtin && str_eq_cstr(s->name, "gl_WorkGroupSize") && !c->local_size_declared) {
        error(c, n->loc, "gl_WorkGroupSize can't be used before the work group size is declared");
        return 0;
    }
    s->used = true;
    if (s->block) {
        s->block->used = true;
    }
    n->sym = s;
    n->ty = s->type;
    if ((s->storage == STORAGE_CONST) || (s->storage == STORAGE_SPEC_CONST)) {
        n->constness = s->constness;
        n->cval = (s->constness != AST_CONST_NONE) ? s->cval : 0;
    }
    return n->ty;
}

static const type_t* check_expr(ctx_t* c, ast_node_t** pn) {
    ast_node_t* n = *pn;
    switch (n->kind) {
        case AST_INT_LIT:
        case AST_UINT_LIT:
        case AST_FLOAT_LIT:
        case AST_BOOL_LIT:
            return check_literal(c, n);
        case AST_IDENT:
            return check_ident(c, n);
        case AST_UNARY:
        case AST_POSTFIX:
            return check_unary(c, n);
        case AST_BINARY:
            return check_binary(c, n);
        case AST_ASSIGN:
            return check_assign(c, n);
        case AST_TERNARY:
            return check_ternary(c, n);
        case AST_COMMA:
            if (!check_expr(c, &n->a) || !check_expr(c, &n->b)) {
                return 0;
            }
            n->ty = n->b->ty;
            return n->ty;
        case AST_CALL:
            return check_call(c, n);
        case AST_CTOR:
            return check_ctor(c, n);
        case AST_INDEX:
            return check_index(c, n);
        case AST_FIELD:
            return check_field(c, n);
        case AST_METHOD:
            return check_method(c, n);
        case AST_INIT_LIST:
            error(c, n->loc, "initializer lists can only be used in declarations");
            return 0;
        case AST_CONVERT:
            return n->ty;
        default:
            return 0;   // AST_INVALID after a parse error
    }
}

// --- layout qualifiers ---

typedef enum {
    LC_VS_IN,
    LC_VS_OUT,
    LC_FS_IN,
    LC_FS_OUT,
    LC_UNIFORM_VAR,     // opaque uniform variable
    LC_UNIFORM_BLOCK,
    LC_BUFFER_BLOCK,
    LC_BLOCK_MEMBER,    // member of a uniform or buffer block
    LC_IO_BLOCK,        // in or out block
    LC_IO_MEMBER,
    LC_CONST,
    LC_DEFAULT_CS_IN,
    LC_DEFAULT_FS_IN,
    LC_DEFAULT_BLOCK,   // layout(...) uniform; and layout(...) buffer;
    LC_DEFAULT_OUT,
    LC_FRAG_DEPTH,
    LC_FRAG_COORD,
    LC_NONE,            // no layout allowed
    LC_NUM,
} layout_ctx_t;

#define LCB(x) (1u << (x))
#define LC_IO (LCB(LC_VS_IN) | LCB(LC_VS_OUT) | LCB(LC_FS_IN) | LCB(LC_FS_OUT))
#define LC_BLOCKS (LCB(LC_UNIFORM_BLOCK) | LCB(LC_BUFFER_BLOCK))

static const char* layout_ctx_names[LC_NUM] = {
    "vertex shader inputs", "vertex shader outputs", "fragment shader inputs", "fragment shader outputs",
    "uniform variables", "uniform blocks", "buffer blocks", "block members", "in/out blocks",
    "in/out block members", "constants", "compute shader 'in' defaults", "fragment shader 'in' defaults",
    "block defaults", "'out' defaults", "gl_FragDepth", "gl_FragCoord", "this declaration",
};

typedef struct {
    const char* name;
    bool value;
    uint32_t ctx;
} layout_id_t;

static const layout_id_t layout_ids[] = {
    { "location", true, LC_IO | LCB(LC_IO_BLOCK) | LCB(LC_IO_MEMBER) },
    { "component", true, LC_IO | LCB(LC_IO_MEMBER) },
    { "index", true, LCB(LC_FS_OUT) },
    { "binding", true, LCB(LC_UNIFORM_VAR) | LC_BLOCKS },
    { "set", true, LCB(LC_UNIFORM_VAR) | LC_BLOCKS },
    { "offset", true, LCB(LC_BLOCK_MEMBER) },
    { "align", true, LCB(LC_BLOCK_MEMBER) | LC_BLOCKS },
    { "shared", false, LC_BLOCKS | LCB(LC_DEFAULT_BLOCK) },
    { "packed", false, LC_BLOCKS | LCB(LC_DEFAULT_BLOCK) },
    { "std140", false, LC_BLOCKS | LCB(LC_DEFAULT_BLOCK) },
    { "std430", false, LC_BLOCKS | LCB(LC_DEFAULT_BLOCK) },
    { "row_major", false, LC_BLOCKS | LCB(LC_BLOCK_MEMBER) | LCB(LC_DEFAULT_BLOCK) },
    { "column_major", false, LC_BLOCKS | LCB(LC_BLOCK_MEMBER) | LCB(LC_DEFAULT_BLOCK) },
    { "push_constant", false, LCB(LC_UNIFORM_BLOCK) },
    { "input_attachment_index", true, LCB(LC_UNIFORM_VAR) },
    { "constant_id", true, LCB(LC_CONST) },
    { "local_size_x", true, LCB(LC_DEFAULT_CS_IN) },
    { "local_size_y", true, LCB(LC_DEFAULT_CS_IN) },
    { "local_size_z", true, LCB(LC_DEFAULT_CS_IN) },
    { "local_size_x_id", true, LCB(LC_DEFAULT_CS_IN) },
    { "local_size_y_id", true, LCB(LC_DEFAULT_CS_IN) },
    { "local_size_z_id", true, LCB(LC_DEFAULT_CS_IN) },
    { "early_fragment_tests", false, LCB(LC_DEFAULT_FS_IN) },
    { "origin_upper_left", false, LCB(LC_FRAG_COORD) },
    { "pixel_center_integer", false, LCB(LC_FRAG_COORD) },
    { "depth_any", false, LCB(LC_FRAG_DEPTH) },
    { "depth_greater", false, LCB(LC_FRAG_DEPTH) },
    { "depth_less", false, LCB(LC_FRAG_DEPTH) },
    { "depth_unchanged", false, LCB(LC_FRAG_DEPTH) },
    { "xfb_buffer", true, LCB(LC_VS_OUT) | LCB(LC_IO_BLOCK) | LCB(LC_IO_MEMBER) | LCB(LC_DEFAULT_OUT) },
    { "xfb_offset", true, LCB(LC_VS_OUT) | LCB(LC_IO_BLOCK) | LCB(LC_IO_MEMBER) },
    { "xfb_stride", true, LCB(LC_VS_OUT) | LCB(LC_IO_BLOCK) | LCB(LC_IO_MEMBER) | LCB(LC_DEFAULT_OUT) },
};

// image formats; kind: sampled type of the image
static const struct { const char* name; type_kind_t kind; } image_formats[] = {
    { "rgba32f", TYPE_FLOAT }, { "rgba16f", TYPE_FLOAT }, { "rg32f", TYPE_FLOAT }, { "rg16f", TYPE_FLOAT },
    { "r11f_g11f_b10f", TYPE_FLOAT }, { "r32f", TYPE_FLOAT }, { "r16f", TYPE_FLOAT }, { "rgba16", TYPE_FLOAT },
    { "rgb10_a2", TYPE_FLOAT }, { "rgba8", TYPE_FLOAT }, { "rg16", TYPE_FLOAT }, { "rg8", TYPE_FLOAT },
    { "r16", TYPE_FLOAT }, { "r8", TYPE_FLOAT }, { "rgba16_snorm", TYPE_FLOAT }, { "rgba8_snorm", TYPE_FLOAT },
    { "rg16_snorm", TYPE_FLOAT }, { "rg8_snorm", TYPE_FLOAT }, { "r16_snorm", TYPE_FLOAT }, { "r8_snorm", TYPE_FLOAT },
    { "rgba32i", TYPE_INT }, { "rgba16i", TYPE_INT }, { "rgba8i", TYPE_INT }, { "rg32i", TYPE_INT },
    { "rg16i", TYPE_INT }, { "rg8i", TYPE_INT }, { "r32i", TYPE_INT }, { "r16i", TYPE_INT }, { "r8i", TYPE_INT },
    { "rgba32ui", TYPE_UINT }, { "rgba16ui", TYPE_UINT }, { "rgb10_a2ui", TYPE_UINT }, { "rgba8ui", TYPE_UINT },
    { "rg32ui", TYPE_UINT }, { "rg16ui", TYPE_UINT }, { "rg8ui", TYPE_UINT }, { "r32ui", TYPE_UINT },
    { "r16ui", TYPE_UINT }, { "r8ui", TYPE_UINT },
};

static bool ieq(str_t s, const char* lit) {
    int n = (int)strlen(lit);
    if (s.len != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        char ch = s.ptr[i];
        if ((ch >= 'A') && (ch <= 'Z')) {
            ch = (char)(ch + 32);
        }
        if (ch != lit[i]) {
            return false;
        }
    }
    return true;
}

static int find_format(str_t name) {
    for (int i = 0; i < SKCC_COUNTOF(image_formats); i++) {
        if (ieq(name, image_formats[i].name)) {
            return i;
        }
    }
    return -1;
}

static bool has_format(const ast_quals_t* q) {
    for (int i = 0; i < q->layout.len; i++) {
        if (find_format(q->layout.items[i].name) >= 0) {
            return true;
        }
    }
    return false;
}

// check all layout entries for a context, evaluate the values;
// image: the image type for format qualifiers (or NULL)
static bool check_layout(ctx_t* c, ast_quals_t* q, layout_ctx_t lc, const type_t* image) {
    bool ok = true;
    for (int i = 0; i < q->layout.len; i++) {
        ast_layout_t* l = &q->layout.items[i];
        const char* name = cname(c, l->name);
        int fmt = find_format(l->name);
        if (fmt >= 0) {
            if (!image || (lc != LC_UNIFORM_VAR)) {
                error(c, l->loc, "image format '%s' needs an image variable", name);
                ok = false;
            } else if (image_formats[fmt].kind != image->elem->kind) {
                error(c, l->loc, "image format '%s' does not match '%s'", name, tname(c, image));
                ok = false;
            } else if (l->value) {
                error(c, l->loc, "layout qualifier '%s' doesn't take a value", name);
                ok = false;
            }
            continue;
        }
        const layout_id_t* id = 0;
        for (int k = 0; k < SKCC_COUNTOF(layout_ids); k++) {
            if (ieq(l->name, layout_ids[k].name)) {
                id = &layout_ids[k];
                break;
            }
        }
        if (!id) {
            error(c, l->loc, "unknown layout qualifier '%s'", name);
            ok = false;
            continue;
        }
        if (!(id->ctx & LCB(lc))) {
            error(c, l->loc, "layout qualifier '%s' can't be used on %s", name, layout_ctx_names[lc]);
            ok = false;
            continue;
        }
        if (id->value != (l->value != 0)) {
            error(c, l->loc, id->value ? "layout qualifier '%s' needs a value" : "layout qualifier '%s' doesn't take a value", name);
            ok = false;
            continue;
        }
        if (l->value) {
            const type_t* t = l->value->ty ? l->value->ty : check_expr(c, &l->value);
            int64_t v = 0;
            if (!t) {
                ok = false;
            } else if ((l->value->constness != AST_CONST_FULL) || !const_int(l->value, &v)) {
                error(c, l->value->loc, "value of layout qualifier '%s' must be a constant integer", name);
                ok = false;
            } else if ((v < 0) || ((t->kind == TYPE_INT) && (l->value->cval->v[0].i < 0))) {
                error(c, l->value->loc, "value of layout qualifier '%s' can't be negative", name);
                ok = false;
            }
        }
    }
    return ok;
}

// value of a checked layout entry, def when not present
static int layout_int(const ast_quals_t* q, const char* name, int def) {
    int v = def;
    for (int i = 0; i < q->layout.len; i++) {
        const ast_layout_t* l = &q->layout.items[i];
        int64_t x = 0;
        if (ieq(l->name, name) && l->value && const_int(l->value, &x)) {
            v = (int)x;
        }
    }
    return v;
}

static bool layout_has(const ast_quals_t* q, const char* name) {
    for (int i = 0; i < q->layout.len; i++) {
        if (ieq(q->layout.items[i].name, name)) {
            return true;
        }
    }
    return false;
}

static void record_layout(sym_t* s, const ast_quals_t* q) {
    s->location = layout_int(q, "location", -1);
    s->binding = layout_int(q, "binding", -1);
    s->set = layout_int(q, "set", -1);
}

// --- qualifier checks ---

static const uint32_t storage_quals = QUAL_CONST | QUAL_IN | QUAL_OUT | QUAL_INOUT | QUAL_UNIFORM | QUAL_BUFFER | QUAL_SHARED;

static int count_bits(uint32_t v) {
    int n = 0;
    for (; v; v &= v - 1) {
        n++;
    }
    return n;
}

static const char* first_qual_name(uint32_t q) {
    for (int i = 0; i < QUAL_NUM_BITS; i++) {
        if (q & (1u << i)) {
            return ast_qual_name(1u << i);
        }
    }
    return "?";
}

// error for qualifiers in 'bad'
static bool reject_quals(ctx_t* c, src_loc_t loc, uint32_t q, uint32_t bad, const char* where) {
    if (q & bad) {
        error(c, loc, "qualifier '%s' can't be used on %s", first_qual_name(q & bad), where);
        return false;
    }
    return true;
}

static bool check_interp(ctx_t* c, src_loc_t loc, uint32_t q) {
    if (count_bits(q & (QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE)) > 1) {
        error(c, loc, "only one interpolation qualifier (flat, smooth, noperspective) is allowed");
        return false;
    }
    if (count_bits(q & (QUAL_CENTROID | QUAL_SAMPLE)) > 1) {
        error(c, loc, "'centroid' and 'sample' can't be used together");
        return false;
    }
    return true;
}

// stage rules for user in/out variables and block members
static bool check_io_type(ctx_t* c, src_loc_t loc, const type_t* t, uint32_t q, storage_t st, bool member) {
    stage_t stage = c->s->stage;
    if (stage == STAGE_CS) {
        error(c, loc, "compute shaders have no user in/out variables");
        return false;
    }
    if (types_contains_opaque(t)) {
        error(c, loc, "in/out variables can't have opaque types");
        return false;
    }
    if (types_contains_kind(t, TYPE_BOOL)) {
        error(c, loc, "in/out variables can't have bool types");
        return false;
    }
    bool vs_in = (stage == STAGE_VS) && (st == STORAGE_IN);
    bool fs_out = (stage == STAGE_FS) && (st == STORAGE_OUT);
    if (vs_in && (types_contains_kind(t, TYPE_BOOL) || (t->kind == TYPE_STRUCT) || ((t->kind == TYPE_ARRAY) && (t->elem->kind == TYPE_STRUCT)))) {
        error(c, loc, "vertex shader inputs can't be structs");
        return false;
    }
    if (fs_out) {
        const type_t* e = (t->kind == TYPE_ARRAY) ? t->elem : t;
        if (!is_scalar_or_vector(e) || (types_base(e) == TYPE_DOUBLE)) {
            error(c, loc, "fragment shader outputs must be float, int or uint scalars or vectors (or arrays of them), not '%s'", tname(c, t));
            return false;
        }
    }
    if ((vs_in || fs_out) && (is_interp_qual(q) || (q & QUAL_INVARIANT))) {
        error(c, loc, "qualifier '%s' can't be used on %s", first_qual_name(q & (QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE | QUAL_CENTROID | QUAL_SAMPLE | QUAL_INVARIANT)),
            vs_in ? "vertex shader inputs" : "fragment shader outputs");
        return false;
    }
    if ((stage == STAGE_FS) && (st == STORAGE_IN) && !(q & QUAL_FLAT) &&
        (types_contains_kind(t, TYPE_INT) || types_contains_kind(t, TYPE_UINT) || types_contains_kind(t, TYPE_DOUBLE))) {
        error(c, loc, "fragment shader inputs with integer or double types must be 'flat'");
        return false;
    }
    if ((q & QUAL_INVARIANT) && (st != STORAGE_OUT)) {
        error(c, loc, "'invariant' can only be used on outputs");
        return false;
    }
    (void)member;
    return check_interp(c, loc, q);
}

static storage_t storage_of(uint32_t q) {
    if (q & QUAL_CONST) {
        return STORAGE_CONST;
    }
    if (q & QUAL_IN) {
        return STORAGE_IN;
    }
    if (q & QUAL_OUT) {
        return STORAGE_OUT;
    }
    if (q & QUAL_UNIFORM) {
        return STORAGE_UNIFORM;
    }
    if (q & QUAL_BUFFER) {
        return STORAGE_BUFFER;
    }
    if (q & QUAL_SHARED) {
        return STORAGE_SHARED;
    }
    return STORAGE_GLOBAL;
}

static layout_ctx_t io_layout_ctx(stage_t stage, storage_t st) {
    if (stage == STAGE_VS) {
        return (st == STORAGE_IN) ? LC_VS_IN : LC_VS_OUT;
    }
    return (st == STORAGE_IN) ? LC_FS_IN : LC_FS_OUT;
}

// --- variable declarations ---

static void redeclare_builtin(ctx_t* c, ast_node_t* n, const type_t* t) {
    stage_t stage = c->s->stage;
    uint32_t q = n->quals.flags & ~(uint32_t)PRECISION_QUALS;
    sym_t* s = builtin_sym(c, n->name);
    bool clip = str_eq_cstr(n->name, "gl_ClipDistance") || str_eq_cstr(n->name, "gl_CullDistance");
    bool ok = false;
    if (!s || s->storage == STORAGE_CONST) {
        ok = false;
    } else if (clip) {
        storage_t want = (stage == STAGE_VS) ? STORAGE_OUT : STORAGE_IN;
        ok = (storage_of(q) == want) && (t->kind == TYPE_ARRAY) && (t->elem == types_scalar(c->ts, TYPE_FLOAT)) && !n->a &&
             check_layout(c, &n->quals, LC_NONE, 0);
        if (ok && (t->count > 8)) {
            error(c, n->loc, "'%s' size must be at most 8", cname(c, n->name));
            return;
        }
    } else if (str_eq_cstr(n->name, "gl_FragDepth")) {
        ok = (storage_of(q) == STORAGE_OUT) && (t == s->type) && check_layout(c, &n->quals, LC_FRAG_DEPTH, 0);
        static const char* modes[] = { "depth_any", "depth_greater", "depth_less", "depth_unchanged" };
        for (int i = 0; ok && (i < 4); i++) {
            if (layout_has(&n->quals, modes[i])) {
                c->s->depth_layout = (depth_layout_t)(DEPTH_LAYOUT_ANY + i);
            }
        }
    } else if (str_eq_cstr(n->name, "gl_FragCoord")) {
        ok = (storage_of(q) == STORAGE_IN) && (t == s->type) && check_layout(c, &n->quals, LC_FRAG_COORD, 0);
        if (ok && layout_has(&n->quals, "pixel_center_integer")) {
            error(c, n->loc, "pixel_center_integer is not supported in Vulkan GLSL");
            return;
        }
    } else if (str_eq_cstr(n->name, "gl_Position") || str_eq_cstr(n->name, "gl_PointSize")) {
        ok = (storage_of(q) == STORAGE_OUT) && (t == s->type) && (n->quals.layout.len == 0) && !n->a;
    }
    if (!ok) {
        error(c, n->loc, "invalid redeclaration of built-in '%s'", cname(c, n->name));
        return;
    }
    if (clip) {
        s->type = t;
    }
    s->quals |= q & (QUAL_INVARIANT | QUAL_PRECISE);
    n->sym = s;
    n->ty = t;
}

static void declare_var(ctx_t* c, ast_node_t* n) {
    bool global = is_global_scope(c);
    uint32_t q = n->quals.flags;
    const type_t* t = decl_type(c, &n->type, &n->array);
    sym_t* s = new_sym(c, SYM_VAR, n->name, n->loc);
    s->decl = n;
    s->quals = q;
    n->sym = s;
    if (!t) {
        declare(c, s);
        return;
    }
    if (count_bits(q & storage_quals) > 1) {
        error(c, n->loc, "only one storage qualifier is allowed");
        declare(c, s);
        return;
    }
    if (global && str_starts_with(n->name, STR("gl_")) && builtin_sym(c, n->name)) {
        redeclare_builtin(c, n, t);
        return;
    }
    check_name(c, n->name, n->loc);
    storage_t st = global ? storage_of(q) : ((q & QUAL_CONST) ? STORAGE_CONST : STORAGE_LOCAL);
    // an implicitly sized array can be redeclared with a size
    sym_t* old = lookup_current(c, n->name);
    if (old && (old->kind == SYM_VAR) && old->type && (old->type->kind == TYPE_ARRAY) && (old->type->count == 0) && !old->builtin) {
        if ((t->kind == TYPE_ARRAY) && (t->elem == old->type->elem) && (t->count > old->max_index) && (old->storage == st) && !n->a) {
            old->type = t;
            old->decl->ty = t;
            n->sym = old;
            n->ty = t;
            return;
        }
    }
    const char* where = global ? "global variables" : "local variables";
    bool ok = true;
    if (t->kind == TYPE_VOID) {
        error(c, n->loc, "variable '%s' can't be void", cname(c, n->name));
        ok = false;
    }
    if (!global) {
        ok = ok && reject_quals(c, n->loc, q, (storage_quals & ~(uint32_t)QUAL_CONST) | QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE |
            QUAL_CENTROID | QUAL_SAMPLE | QUAL_PATCH | MEMORY_QUALS | QUAL_INVARIANT, where);
        ok = ok && check_layout(c, &n->quals, LC_NONE, 0);
    } else {
        ok = ok && reject_quals(c, n->loc, q, QUAL_INOUT | QUAL_PATCH, where);
    }
    if (ok && types_contains_opaque(t) && (st != STORAGE_UNIFORM)) {
        error(c, n->loc, "opaque type '%s' can only be used for uniforms and function parameters", tname(c, t));
        ok = false;
    }
    if (ok && (st != STORAGE_IN) && (st != STORAGE_OUT)) {
        ok = reject_quals(c, n->loc, q, QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE | QUAL_CENTROID | QUAL_SAMPLE | QUAL_INVARIANT, where);
    }
    if (ok && (q & MEMORY_QUALS) && !(t->kind == TYPE_IMAGE || ((t->kind == TYPE_ARRAY) && (t->elem->kind == TYPE_IMAGE)))) {
        error(c, n->loc, "memory qualifiers can only be used on images and buffer blocks");
        ok = false;
    }
    if (ok) {
        switch (st) {
            case STORAGE_UNIFORM: {
                const type_t* e = t;
                while (e->kind == TYPE_ARRAY) {
                    e = e->elem;
                }
                if (!types_is_opaque(e)) {
                    error(c, n->loc, "non-opaque uniforms outside a block are not allowed in Vulkan GLSL ('%s')", cname(c, n->name));
                    ok = false;
                } else if (e->kind == TYPE_SAMPLER || e->kind == TYPE_SAMPLED || e->kind == TYPE_TEXTURE || e->kind == TYPE_IMAGE || e->kind == TYPE_SUBPASS) {
                    ok = check_layout(c, &n->quals, LC_UNIFORM_VAR, (e->kind == TYPE_IMAGE) ? e : 0);
                    if (ok && layout_has(&n->quals, "input_attachment_index") && (e->kind != TYPE_SUBPASS)) {
                        error(c, n->loc, "input_attachment_index can only be used on subpass inputs");
                        ok = false;
                    }
                    if (ok && (e->kind == TYPE_SUBPASS) && !layout_has(&n->quals, "input_attachment_index")) {
                        error(c, n->loc, "subpass input '%s' needs layout(input_attachment_index=N)", cname(c, n->name));
                        ok = false;
                    }
                    if (ok && (e->kind == TYPE_SUBPASS) && (c->s->stage != STAGE_FS)) {
                        error(c, n->loc, "subpass inputs are only allowed in fragment shaders");
                        ok = false;
                    }
                }
                break;
            }
            case STORAGE_BUFFER:
                error(c, n->loc, "'buffer' can only be used on interface blocks");
                ok = false;
                break;
            case STORAGE_SHARED:
                if (c->s->stage != STAGE_CS) {
                    error(c, n->loc, "'shared' variables are only allowed in compute shaders");
                    ok = false;
                }
                ok = ok && check_layout(c, &n->quals, LC_NONE, 0);
                break;
            case STORAGE_IN:
            case STORAGE_OUT:
                ok = check_io_type(c, n->loc, t, q, st, false) && check_layout(c, &n->quals, io_layout_ctx(c->s->stage, st), 0);
                break;
            case STORAGE_CONST:
                if (global && layout_has(&n->quals, "constant_id")) {
                    ok = check_layout(c, &n->quals, LC_CONST, 0);
                    if (ok && (!types_is_scalar(t))) {
                        error(c, n->loc, "specialization constants must be scalars");
                        ok = false;
                    }
                    st = STORAGE_SPEC_CONST;
                } else {
                    ok = check_layout(c, &n->quals, LC_NONE, 0);
                }
                break;
            default:
                ok = check_layout(c, &n->quals, LC_NONE, 0);
                break;
        }
    }
    s->storage = st;
    // initializer
    if (n->a) {
        if ((st == STORAGE_IN) || (st == STORAGE_OUT) || (st == STORAGE_UNIFORM) || (st == STORAGE_SHARED) || (st == STORAGE_BUFFER)) {
            error(c, n->a->loc, "%s variables can't have initializers", sema_storage_name(st));
            ok = false;
        } else if (n->a->kind == AST_INIT_LIST) {
            const type_t* it = init_list(c, &n->a, t);
            ok = ok && (it != 0);
            t = it ? it : t;
        } else if (check_expr(c, &n->a)) {
            const type_t* it = n->a->ty;
            if ((t->kind == TYPE_ARRAY) && (t->count == 0) && (it->kind == TYPE_ARRAY) && (it->elem == t->elem)) {
                t = it;     // size from the initializer
            }
            ok = ok && coerce(c, &n->a, t, "initializer");
        } else {
            ok = false;
        }
    } else if (st == STORAGE_CONST || st == STORAGE_SPEC_CONST) {
        error(c, n->loc, "const variable '%s' needs an initializer", cname(c, n->name));
        ok = false;
    }
    if (ok && types_has_unsized(t)) {
        bool implicit = ((st == STORAGE_GLOBAL) || (st == STORAGE_LOCAL) || (st == STORAGE_IN) || (st == STORAGE_OUT)) &&
                        (t->kind == TYPE_ARRAY) && !types_has_unsized(t->elem);
        if (!implicit) {
            error(c, n->loc, "array '%s' needs a size", cname(c, n->name));
            ok = false;
        } else {
            arr_push(c->a, &c->implicit, s);
        }
    }
    if (ok && n->a && ((st == STORAGE_CONST) || (st == STORAGE_SPEC_CONST))) {
        uint8_t k = n->a->constness;
        if (global && (k == AST_CONST_NONE)) {
            error(c, n->a->loc, "initializer of global const '%s' must be a constant expression", cname(c, n->name));
            ok = false;
        }
        if (st == STORAGE_SPEC_CONST) {
            if (!n->a->cval) {
                error(c, n->a->loc, "default value of specialization constant '%s' must be a constant", cname(c, n->name));
                ok = false;
            }
            s->constness = AST_CONST_SPEC;
            s->cval = n->a->cval;
        } else {
            s->constness = k;
            s->cval = (k != AST_CONST_NONE) ? n->a->cval : 0;
        }
    }
    s->type = ok ? t : 0;
    n->ty = s->type;
    record_layout(s, &n->quals);
    declare(c, s);
    if (global && ok) {
        arr_push(c->a, &c->s->globals, s);
    }
}

// --- interface blocks ---

static void declare_block(ctx_t* c, ast_node_t* n) {
    uint32_t q = n->quals.flags;
    stage_t stage = c->s->stage;
    storage_t st = storage_of(q);
    if ((count_bits(q & storage_quals) != 1) || ((st != STORAGE_UNIFORM) && (st != STORAGE_BUFFER) && (st != STORAGE_IN) && (st != STORAGE_OUT))) {
        error(c, n->loc, "block '%s' needs one of the storage qualifiers uniform, buffer, in or out", cname(c, n->name));
        return;
    }
    bool io = (st == STORAGE_IN) || (st == STORAGE_OUT);
    if (io && ((stage == STAGE_CS) || ((stage == STAGE_VS) && (st == STORAGE_IN)) || ((stage == STAGE_FS) && (st == STORAGE_OUT)))) {
        error(c, n->loc, "%s blocks are not allowed in %s shaders", sema_storage_name(st), stage_name(stage));
        return;
    }
    if (str_eq_cstr(n->name, "gl_PerVertex")) {
        // redeclaration of the built-in output block: members must be built-ins
        bool ok = (stage == STAGE_VS) && (st == STORAGE_OUT) && (n->inst.len == 0);
        for (int i = 0; ok && (i < n->list.len); i++) {
            ast_node_t* m = n->list.items[i];
            sym_t* b = builtin_sym(c, m->name);
            const type_t* mt = decl_type(c, &m->type, &m->array);
            ok = b && mt && (b->storage == STORAGE_OUT) && ((mt == b->type) || ((mt->kind == TYPE_ARRAY) && (b->type->kind == TYPE_ARRAY)));
            if (ok) {
                b->quals |= m->quals.flags & (QUAL_INVARIANT | QUAL_PRECISE);
                if (mt->kind == TYPE_ARRAY) {
                    b->type = mt;
                }
            }
        }
        if (!ok) {
            error(c, n->loc, "invalid redeclaration of gl_PerVertex");
        }
        return;
    }
    check_name(c, n->name, n->loc);
    for (int i = 0; i < c->blocks.len; i++) {
        ast_node_t* o = c->blocks.items[i];
        if (str_eq(o->name, n->name) && (storage_of(o->quals.flags) == st)) {
            error(c, n->loc, "redefinition of block '%s'", cname(c, n->name));
            return;
        }
    }
    arr_push(c->a, &c->blocks, n);
    bool push = (st == STORAGE_UNIFORM) && layout_has(&n->quals, "push_constant");
    layout_ctx_t lc = io ? LC_IO_BLOCK : (st == STORAGE_UNIFORM) ? LC_UNIFORM_BLOCK : LC_BUFFER_BLOCK;
    bool ok = check_layout(c, &n->quals, lc, 0);
    ok = ok && reject_quals(c, n->loc, q, io ? (MEMORY_QUALS | QUAL_SHARED) : (QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE | QUAL_CENTROID | QUAL_SAMPLE | QUAL_INVARIANT | QUAL_PATCH), "this block");
    if (ok && (st == STORAGE_UNIFORM)) {
        ok = reject_quals(c, n->loc, q, MEMORY_QUALS, "uniform blocks");
    }
    if (ok && io) {
        ok = check_interp(c, n->loc, q);
    }
    if (!ok) {
        return;
    }
    block_defaults_t* def = (st == STORAGE_BUFFER) ? &c->buffer_defaults : &c->uniform_defaults;
    bool std430 = push || ((st == STORAGE_BUFFER) && def->std430);
    if (layout_has(&n->quals, "std430")) {
        std430 = true;
    } else if (layout_has(&n->quals, "std140")) {
        std430 = false;
    }
    if (std430 && (st == STORAGE_UNIFORM) && !push) {
        error(c, n->loc, "std430 can't be used on uniform blocks (only on buffer and push_constant blocks)");
        return;
    }
    if (push) {
        if (c->has_push_constant) {
            error(c, n->loc, "only one push_constant block is allowed");
            return;
        }
        if (layout_has(&n->quals, "binding") || layout_has(&n->quals, "set")) {
            error(c, n->loc, "push_constant blocks can't have a binding or set");
            return;
        }
        c->has_push_constant = true;
    }
    bool block_row_major = def->row_major;
    if (layout_has(&n->quals, "row_major")) {
        block_row_major = true;
    } else if (layout_has(&n->quals, "column_major")) {
        block_row_major = false;
    }
    type_t* bt = types_new_struct(c->ts, n->name, n->list.len);
    bt->is_block = true;
    bt->rule = std430 ? LAYOUT_STD430 : LAYOUT_STD140;
    int offset = 0;
    for (int i = 0; i < n->list.len; i++) {
        ast_node_t* m = n->list.items[i];
        uint32_t mq = m->quals.flags;
        if (m->type.struct_def) {
            error(c, m->type.loc, "embedded struct definitions are not supported");
            return;
        }
        const type_t* mt = decl_type(c, &m->type, &m->array);
        if (!mt) {
            return;
        }
        m->ty = mt;
        for (int k = 0; k < i; k++) {
            if (str_eq(n->list.items[k]->name, m->name)) {
                error(c, m->loc, "duplicate member '%s'", cname(c, m->name));
                return;
            }
        }
        if (mt->kind == TYPE_VOID || types_contains_opaque(mt)) {
            error(c, m->loc, "block member '%s' can't have type '%s'", cname(c, m->name), tname(c, mt));
            return;
        }
        if (mq & storage_quals & ~q) {
            error(c, m->loc, "block member '%s' has another storage qualifier than its block", cname(c, m->name));
            return;
        }
        if (types_has_unsized(mt) && !((st == STORAGE_BUFFER) && (i == n->list.len - 1) && (mt->kind == TYPE_ARRAY) && (mt->count == 0) && !types_has_unsized(mt->elem))) {
            error(c, m->loc, "only the last member of a buffer block can be an unsized array");
            return;
        }
        bt->members[i].name = m->name;
        bt->members[i].type = mt;
        bt->members[i].decl = m;
        bt->members[i].loc = m->loc;
        if (io) {
            if (!reject_quals(c, m->loc, mq, MEMORY_QUALS | QUAL_SHARED, "in/out block members") ||
                !check_io_type(c, m->loc, mt, mq | q, st, true) || !check_layout(c, &m->quals, LC_IO_MEMBER, 0)) {
                return;
            }
            continue;
        }
        if (!reject_quals(c, m->loc, mq, QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE | QUAL_CENTROID | QUAL_SAMPLE | QUAL_INVARIANT | QUAL_PATCH, "block members") ||
            !check_layout(c, &m->quals, LC_BLOCK_MEMBER, 0)) {
            return;
        }
        if ((st == STORAGE_UNIFORM) && !reject_quals(c, m->loc, mq, MEMORY_QUALS, "uniform block members")) {
            return;
        }
        bool rm = block_row_major;
        if (layout_has(&m->quals, "row_major")) {
            rm = true;
        } else if (layout_has(&m->quals, "column_major")) {
            rm = false;
        }
        type_layout_t ml = types_layout(mt, bt->rule, rm);
        int align = ml.align;
        int explicit_align = layout_int(&m->quals, "align", layout_int(&n->quals, "align", 0));
        if (explicit_align > 0) {
            if (explicit_align & (explicit_align - 1)) {
                error(c, m->loc, "align must be a power of 2");
                return;
            }
            align = SKCC_MAX(align, explicit_align);
        }
        int explicit_offset = layout_int(&m->quals, "offset", -1);
        if (explicit_offset >= 0) {
            if ((explicit_offset % ml.align) != 0) {
                error(c, m->loc, "offset %d of member '%s' is not a multiple of its alignment %d", explicit_offset, cname(c, m->name), ml.align);
                return;
            }
            offset = explicit_offset;
        }
        offset = ((offset + align - 1) / align) * align;
        // Vulkan GLSL: explicit offsets can be in any order, members must not overlap
        for (int k = 0; k < i; k++) {
            int o = bt->members[k].offset;
            int size = types_layout(bt->members[k].type, bt->rule, bt->members[k].row_major).size;
            if ((offset < o + size) && (o < offset + SKCC_MAX(ml.size, 1))) {
                error(c, m->loc, "member '%s' at offset %d overlaps member '%.*s'", cname(c, m->name), offset, STR_ARG(bt->members[k].name));
                return;
            }
        }
        bt->members[i].offset = offset;
        bt->members[i].row_major = rm;
        offset += ml.size;
    }
    const type_t* vt = bt;
    if (ast_is_array(&n->inst_array)) {
        vt = apply_array(c, bt, &n->inst_array);
        if (!vt) {
            return;
        }
        if (types_has_unsized(vt)) {
            error(c, n->loc, "block arrays need a size");
            return;
        }
        if (push) {
            error(c, n->loc, "push_constant blocks can't be arrays");
            return;
        }
    }
    sym_t* bs = new_sym(c, SYM_VAR, n->inst, n->loc);
    bs->type = vt;
    bs->storage = push ? STORAGE_PUSH_CONSTANT : st;
    bs->quals = q;
    bs->decl = n;
    record_layout(bs, &n->quals);
    n->sym = bs;
    n->ty = vt;
    arr_push(c->a, &c->s->globals, bs);
    if (n->inst.len > 0) {
        check_name(c, n->inst, n->loc);
        declare(c, bs);
        return;
    }
    for (int i = 0; i < n->list.len; i++) {
        ast_node_t* m = n->list.items[i];
        check_name(c, m->name, m->loc);
        sym_t* ms = new_sym(c, SYM_VAR, m->name, m->loc);
        ms->type = bt->members[i].type;
        ms->storage = bs->storage;
        ms->quals = q | m->quals.flags;
        ms->decl = m;
        ms->block = bs;
        ms->member = i;
        m->sym = ms;
        declare(c, ms);
    }
}

// --- functions ---

static bool same_params(const sym_t* f, const type_t** params, int n) {
    if (f->num_params != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        if (f->params[i] != params[i]) {
            return false;
        }
    }
    return true;
}

static void check_block_stmts(ctx_t* c, ast_node_t* block);

static void declare_function(ctx_t* c, ast_node_t* n) {
    if (!is_global_scope(c)) {
        error(c, n->loc, "functions can only be declared at global scope");
        return;
    }
    const type_t* ret = resolve_type(c, &n->type);
    if (!ret) {
        return;
    }
    if ((n->quals.flags & ~(uint32_t)(PRECISION_QUALS | QUAL_PRECISE)) || (n->quals.layout.len > 0)) {
        error(c, n->loc, "the return type of a function can only have precision qualifiers");
        return;
    }
    if (types_contains_opaque(ret) || types_has_unsized(ret)) {
        error(c, n->loc, "functions can't return '%s'", tname(c, ret));
        return;
    }
    int np = n->list.len;
    const type_t** params = ARENA_NEW_N(c->a, const type_t*, np + 1);
    uint32_t* pquals = ARENA_NEW_N(c->a, uint32_t, np + 1);
    for (int i = 0; i < np; i++) {
        ast_node_t* p = n->list.items[i];
        uint32_t q = p->quals.flags;
        const type_t* t = decl_type(c, &p->type, &p->array);
        if (!t) {
            return;
        }
        p->ty = t;
        if (t->kind == TYPE_VOID) {
            error(c, p->loc, "parameters can't be void");
            return;
        }
        if (count_bits(q & (QUAL_IN | QUAL_OUT | QUAL_INOUT)) > 1) {
            error(c, p->loc, "only one of in, out, inout is allowed");
            return;
        }
        if (!reject_quals(c, p->loc, q, QUAL_UNIFORM | QUAL_BUFFER | QUAL_SHARED | QUAL_FLAT | QUAL_SMOOTH | QUAL_NOPERSPECTIVE |
            QUAL_CENTROID | QUAL_SAMPLE | QUAL_PATCH | QUAL_INVARIANT, "parameters") || !check_layout(c, &p->quals, LC_NONE, 0)) {
            return;
        }
        if ((q & QUAL_CONST) && (q & (QUAL_OUT | QUAL_INOUT))) {
            error(c, p->loc, "'const' parameters can't be out or inout");
            return;
        }
        if (types_contains_opaque(t) && (q & (QUAL_OUT | QUAL_INOUT))) {
            error(c, p->loc, "opaque parameters can only be 'in'");
            return;
        }
        const type_t* et = t;
        while (et->kind == TYPE_ARRAY) {
            et = et->elem;
        }
        if ((q & MEMORY_QUALS) && (et->kind != TYPE_IMAGE)) {
            error(c, p->loc, "memory qualifiers can only be used on image parameters");
            return;
        }
        if (types_has_unsized(t)) {
            error(c, p->loc, "array parameters need a size");
            return;
        }
        if (!(q & (QUAL_OUT | QUAL_INOUT))) {
            q |= QUAL_IN;
        }
        params[i] = t;
        pquals[i] = q;
    }
    n->ty = ret;
    if (str_starts_with(n->name, STR("gl_"))) {
        check_name(c, n->name, n->loc);
        return;
    }
    // earlier declaration of the same function
    sym_t* funcs[64];
    int num = user_funcs(c, n->name, funcs, SKCC_COUNTOF(funcs));
    sym_t* f = 0;
    for (int i = 0; i < num; i++) {
        if (same_params(funcs[i], params, np)) {
            f = funcs[i];
        }
    }
    if (f) {
        if (f->type != ret) {
            error(c, n->loc, "function '%s' differs from an earlier declaration only in the return type", cname(c, n->name));
            return;
        }
        for (int i = 0; i < np; i++) {
            uint32_t mask = QUAL_IN | QUAL_OUT | QUAL_INOUT | QUAL_CONST;
            if ((f->param_quals[i] & mask) != (pquals[i] & mask)) {
                error(c, n->list.items[i]->loc, "parameter qualifiers of '%s' differ from an earlier declaration", cname(c, n->name));
                return;
            }
        }
        if (f->def && n->b) {
            error(c, n->loc, "redefinition of function '%s'", cname(c, n->name));
            return;
        }
    } else {
        const builtin_sig_arr_t* sigs = builtins_lookup(&c->s->builtins, n->name);
        for (int i = 0; sigs && (i < sigs->len); i++) {
            bool same = (sigs->items[i].num_params == np);
            for (int k = 0; same && (k < np); k++) {
                same = (sigs->items[i].params[k] == params[k]);
            }
            if (same) {
                error(c, n->loc, "built-in function '%s' can't be redeclared", cname(c, n->name));
                return;
            }
        }
        sym_t* other = lookup_current(c, n->name);
        if (other && (other->kind != SYM_FUNC)) {
            error(c, n->loc, "redefinition of '%s'", cname(c, n->name));
            return;
        }
        f = new_sym(c, SYM_FUNC, n->name, n->loc);
        f->type = ret;
        f->decl = n;
        f->num_params = np;
        f->params = params;
        f->param_quals = pquals;
        declare(c, f);
        arr_push(c->a, &c->s->funcs, f);
        if (str_eq_cstr(n->name, "main")) {
            if ((ret->kind != TYPE_VOID) || (np > 0)) {
                error(c, n->loc, "'main' must be declared as 'void main()'");
                return;
            }
            c->s->main = f;
        }
    }
    n->sym = f;
    if (!n->b) {
        return;
    }
    f->def = n;
    c->func = f;
    push_scope(c);
    for (int i = 0; i < np; i++) {
        ast_node_t* p = n->list.items[i];
        if (p->name.len == 0) {
            continue;
        }
        check_name(c, p->name, p->loc);
        sym_t* ps = new_sym(c, SYM_VAR, p->name, p->loc);
        ps->type = params[i];
        ps->storage = STORAGE_PARAM;
        ps->quals = pquals[i];
        ps->decl = p;
        p->sym = ps;
        declare(c, ps);
    }
    check_block_stmts(c, n->b);     // the body shares the scope of the parameters
    pop_scope(c);
    c->func = 0;
}

// --- statements ---

static bool check_cond(ctx_t* c, ast_node_t** pn, const char* what) {
    ast_node_t* n = *pn;
    const type_t* t = 0;
    if (n->kind == AST_VAR_DECL) {
        declare_var(c, n);
        t = n->ty;
    } else {
        t = check_expr(c, pn);
    }
    if (!t) {
        return false;
    }
    if (t != types_scalar(c->ts, TYPE_BOOL)) {
        error(c, n->loc, "%s condition must be a bool, not '%s'", what, tname(c, t));
        return false;
    }
    return true;
}

static void check_block_stmts(ctx_t* c, ast_node_t* block) {
    for (int i = 0; i < block->list.len; i++) {
        check_stmt(c, block->list.items[i]);
    }
}

// loop body: a compound statement does not open a new scope
static void check_loop_body(ctx_t* c, ast_node_t* n) {
    if (!n) {
        return;
    }
    c->loop_depth++;
    c->break_depth++;
    if (n->kind == AST_BLOCK) {
        check_block_stmts(c, n);
    } else {
        check_stmt(c, n);
    }
    c->loop_depth--;
    c->break_depth--;
}

static void check_switch(ctx_t* c, ast_node_t* n) {
    const type_t* t = check_expr(c, &n->a);
    if (t && (!types_is_scalar(t) || !types_is_integer(t))) {
        error(c, n->a->loc, "switch expression must be an int or uint scalar, not '%s'", tname(c, t));
        t = 0;
    }
    push_scope(c);
    c->break_depth++;
    ARR(uint32_t) values = { 0 };
    bool has_default = false;
    for (int i = 0; i < n->list.len; i++) {
        ast_node_t* s = n->list.items[i];
        bool label = (s->kind == AST_CASE) || (s->kind == AST_DEFAULT);
        if ((i == 0) && !label) {
            error(c, s->loc, "statement before the first case label of a switch");
        }
        if (s->kind == AST_DEFAULT) {
            if (has_default) {
                error(c, s->loc, "more than one default label in a switch");
            }
            has_default = true;
        } else if (s->kind == AST_CASE) {
            const type_t* lt = check_expr(c, &s->a);
            if (!lt || !t) {
                continue;
            }
            if ((s->a->constness != AST_CONST_FULL) || !types_is_scalar(lt) || !types_is_integer(lt)) {
                error(c, s->a->loc, "case label must be a constant int or uint expression");
                continue;
            }
            if (!coerce(c, &s->a, t, "case label")) {
                continue;
            }
            uint32_t v = s->a->cval->v[0].u;
            for (int k = 0; k < values.len; k++) {
                if (values.items[k] == v) {
                    error(c, s->a->loc, "duplicate case label");
                }
            }
            arr_push(c->a, &values, v);
        } else {
            check_stmt(c, s);
        }
    }
    if ((n->list.len > 0) && ((arr_last(&n->list)->kind == AST_CASE) || (arr_last(&n->list)->kind == AST_DEFAULT))) {
        error(c, arr_last(&n->list)->loc, "the last case label of a switch needs a statement");
    }
    c->break_depth--;
    pop_scope(c);
}

static void check_stmt(ctx_t* c, ast_node_t* n) {
    if (!n) {
        return;
    }
    switch (n->kind) {
        case AST_BLOCK:
            push_scope(c);
            check_block_stmts(c, n);
            pop_scope(c);
            break;
        case AST_EMPTY:
            break;
        case AST_EXPR_STMT:
            check_expr(c, &n->a);
            break;
        case AST_DECL_STMT:
            for (int i = 0; i < n->list.len; i++) {
                ast_node_t* d = n->list.items[i];
                switch (d->kind) {
                    case AST_VAR_DECL:
                        declare_var(c, d);
                        break;
                    case AST_STRUCT:
                        declare_struct(c, d);
                        break;
                    case AST_PRECISION:
                        break;
                    case AST_FUNC:
                        error(c, d->loc, "functions can only be declared at global scope");
                        break;
                    default:
                        error(c, d->loc, "this declaration is only allowed at global scope");
                        break;
                }
            }
            break;
        case AST_IF:
            check_cond(c, &n->a, "if");
            push_scope(c);
            check_stmt(c, n->b);
            pop_scope(c);
            push_scope(c);
            check_stmt(c, n->c);
            pop_scope(c);
            break;
        case AST_FOR:
            push_scope(c);
            check_stmt(c, n->a);
            if (n->b) {
                check_cond(c, &n->b, "for");
            }
            if (n->c) {
                check_expr(c, &n->c);
            }
            check_loop_body(c, n->d);
            pop_scope(c);
            break;
        case AST_WHILE:
            push_scope(c);
            check_cond(c, &n->a, "while");
            check_loop_body(c, n->d);
            pop_scope(c);
            break;
        case AST_DO:
            push_scope(c);
            c->loop_depth++;
            c->break_depth++;
            check_stmt(c, n->d);
            c->loop_depth--;
            c->break_depth--;
            pop_scope(c);
            check_cond(c, &n->a, "do-while");
            break;
        case AST_SWITCH:
            check_switch(c, n);
            break;
        case AST_CASE:
        case AST_DEFAULT:
            error(c, n->loc, "case label outside of a switch");
            break;
        case AST_BREAK:
            if (c->break_depth == 0) {
                error(c, n->loc, "'break' outside of a loop or switch");
            }
            break;
        case AST_CONTINUE:
            if (c->loop_depth == 0) {
                error(c, n->loc, "'continue' outside of a loop");
            }
            break;
        case AST_DISCARD:
            if (c->s->stage != STAGE_FS) {
                error(c, n->loc, "'discard' is only allowed in fragment shaders");
            }
            break;
        case AST_RETURN: {
            const type_t* ret = c->func->type;
            if (n->a) {
                if (!check_expr(c, &n->a)) {
                    break;
                }
                if (ret->kind == TYPE_VOID) {
                    error(c, n->loc, "void function '%s' can't return a value", cname(c, c->func->name));
                } else {
                    coerce(c, &n->a, ret, "return");
                }
            } else if (ret->kind != TYPE_VOID) {
                error(c, n->loc, "function '%s' must return a value", cname(c, c->func->name));
            }
            break;
        }
        default:
            break;  // AST_INVALID after a parse error
    }
}

// --- global declarations ---

static void check_layout_default(ctx_t* c, ast_node_t* n) {
    uint32_t q = n->quals.flags;
    storage_t st = storage_of(q);
    stage_t stage = c->s->stage;
    if ((count_bits(q & storage_quals) != 1) || (q & ~storage_quals)) {
        error(c, n->loc, "a layout default declaration needs exactly one of in, out, uniform, buffer");
        return;
    }
    if ((st == STORAGE_IN) && (stage == STAGE_CS)) {
        if (!check_layout(c, &n->quals, LC_DEFAULT_CS_IN, 0)) {
            return;
        }
        c->local_size_declared = true;
        static const char* names[3] = { "local_size_x", "local_size_y", "local_size_z" };
        static const char* id_names[3] = { "local_size_x_id", "local_size_y_id", "local_size_z_id" };
        static const int max[3] = { 1024, 1024, 64 };
        for (int i = 0; i < 3; i++) {
            if (layout_has(&n->quals, names[i])) {
                int v = layout_int(&n->quals, names[i], 1);
                if ((v < 1) || (v > max[i])) {
                    error(c, n->loc, "%s must be in the range 1..%d", names[i], max[i]);
                    return;
                }
                if (c->local_size_set[i] && (c->s->local_size[i] != v)) {
                    error(c, n->loc, "%s differs from an earlier declaration", names[i]);
                    return;
                }
                c->s->local_size[i] = v;
                c->local_size_set[i] = true;
            }
            if (layout_has(&n->quals, id_names[i])) {
                c->s->local_size_id[i] = layout_int(&n->quals, id_names[i], -1);
            }
        }
        sym_t* wgs = builtin_sym(c, STR("gl_WorkGroupSize"));
        if (wgs) {
            bool spec = (c->s->local_size_id[0] >= 0) || (c->s->local_size_id[1] >= 0) || (c->s->local_size_id[2] >= 0);
            wgs->constness = spec ? AST_CONST_SPEC : AST_CONST_FULL;
            const_val_t* cv = types_new_const(c->a, wgs->type);
            for (int i = 0; i < 3; i++) {
                cv->v[i].u = (uint32_t)c->s->local_size[i];
            }
            wgs->cval = cv;
        }
        return;
    }
    if ((st == STORAGE_IN) && (stage == STAGE_FS)) {
        if (check_layout(c, &n->quals, LC_DEFAULT_FS_IN, 0)) {
            c->s->early_fragment_tests |= layout_has(&n->quals, "early_fragment_tests");
        }
        return;
    }
    if ((st == STORAGE_UNIFORM) || (st == STORAGE_BUFFER)) {
        if (!check_layout(c, &n->quals, LC_DEFAULT_BLOCK, 0)) {
            return;
        }
        block_defaults_t* d = (st == STORAGE_UNIFORM) ? &c->uniform_defaults : &c->buffer_defaults;
        if (layout_has(&n->quals, "row_major")) {
            d->row_major = true;
        } else if (layout_has(&n->quals, "column_major")) {
            d->row_major = false;
        }
        if (layout_has(&n->quals, "std430")) {
            if (st == STORAGE_UNIFORM) {
                error(c, n->loc, "std430 can't be the default for uniform blocks");
                return;
            }
            d->std430 = true;
        } else if (layout_has(&n->quals, "std140")) {
            d->std430 = false;
        }
        return;
    }
    if ((st == STORAGE_OUT) && (stage == STAGE_VS)) {
        check_layout(c, &n->quals, LC_DEFAULT_OUT, 0);
        return;
    }
    error(c, n->loc, "invalid layout default declaration for %s shaders", stage_name(stage));
}

static void check_redecl(ctx_t* c, ast_node_t* n) {
    uint32_t q = n->quals.flags;
    if ((q & ~(uint32_t)(QUAL_INVARIANT | QUAL_PRECISE)) || (n->quals.layout.len > 0)) {
        error(c, n->loc, "a redeclaration of '%s' can only add 'invariant' or 'precise'", cname(c, n->name));
        return;
    }
    sym_t* s = lookup(c, n->name);
    if (!s) {
        s = builtin_sym(c, n->name);
    }
    if (!s || (s->kind != SYM_VAR)) {
        error(c, n->loc, "undeclared identifier '%s'", cname(c, n->name));
        return;
    }
    if ((q & QUAL_INVARIANT) && (s->storage != STORAGE_OUT)) {
        error(c, n->loc, "'invariant' can only be used on outputs");
        return;
    }
    s->quals |= q;
    n->sym = s;
}

static void check_global(ctx_t* c, ast_node_t* n) {
    switch (n->kind) {
        case AST_PRECISION: {
            const type_t* t = resolve_type(c, &n->type);
            if (t && !((t == types_scalar(c->ts, TYPE_FLOAT)) || (t == types_scalar(c->ts, TYPE_INT)) || types_is_opaque(t))) {
                error(c, n->loc, "precision can only be set for float, int and opaque types");
            }
            break;
        }
        case AST_STRUCT:
            declare_struct(c, n);
            break;
        case AST_FUNC:
            declare_function(c, n);
            break;
        case AST_VAR_DECL:
            declare_var(c, n);
            break;
        case AST_IFACE_BLOCK:
            declare_block(c, n);
            break;
        case AST_LAYOUT_DEFAULT:
            check_layout_default(c, n);
            break;
        case AST_REDECL:
            check_redecl(c, n);
            break;
        default:
            break;
    }
}

// --- final checks ---

// 0 white, 1 on the stack, 2 done
static bool find_recursion(ctx_t* c, sym_t* f, uint8_t* color) {
    int i = 0;
    for (; i < c->s->funcs.len; i++) {
        if (c->s->funcs.items[i] == f) {
            break;
        }
    }
    if (color[i] == 1) {
        error(c, f->loc, "function '%s' is recursive (recursion is not allowed)", cname(c, f->name));
        return true;
    }
    if (color[i] == 2) {
        return false;
    }
    color[i] = 1;
    for (int k = 0; k < f->calls.len; k++) {
        if (find_recursion(c, f->calls.items[k], color)) {
            return true;
        }
    }
    color[i] = 2;
    return false;
}

static void final_checks(ctx_t* c) {
    sema_t* s = c->s;
    for (int i = 0; i < c->implicit.len; i++) {
        sym_t* g = c->implicit.items[i];
        if (!g->type || (g->type->kind != TYPE_ARRAY) || (g->type->count != 0)) {
            continue;
        }
        if (g->max_index >= 0) {
            g->type = types_array(c->ts, g->type->elem, g->max_index + 1);
            if (g->decl) {
                g->decl->ty = g->type;
            }
        } else if (!g->builtin) {
            error(c, g->loc, "array '%s' has no size (declare a size or use constant indices)", cname(c, g->name));
        }
    }
    for (int i = 0; i < s->funcs.len; i++) {
        sym_t* f = s->funcs.items[i];
        if (f->used && !f->def) {
            error(c, f->call_loc, "function '%s' is called but not defined", cname(c, f->name));
        }
    }
    // global initializers run at the start of main
    if (s->main) {
        for (int i = 0; i < c->global_calls.len; i++) {
            add_unique(c->a, &s->main->calls, c->global_calls.items[i]);
        }
    }
    uint8_t* color = ARENA_NEW_N(c->a, uint8_t, s->funcs.len + 1);
    for (int i = 0; i < s->funcs.len; i++) {
        if (find_recursion(c, s->funcs.items[i], color)) {
            break;
        }
    }
    if (!s->main || !s->main->def) {
        error(c, s->root->loc, "missing 'void main()' function");
    }
}

bool sema_run(sema_t* s, arena_t* a, diag_t* d, ast_node_t* root, stage_t stage) {
    memset(s, 0, sizeof(*s));
    s->stage = stage;
    s->root = root;
    for (int i = 0; i < 3; i++) {
        s->local_size[i] = 1;
        s->local_size_id[i] = -1;
    }
    types_init(&s->types, a);
    builtins_init(&s->builtins, a, &s->types);
    ctx_t c;
    memset(&c, 0, sizeof(c));
    c.s = s;
    c.a = a;
    c.d = d;
    c.ts = &s->types;
    c.buffer_defaults.std430 = true;     // buffer blocks: std430 unless a default says std140
    int num_errors = d->num_errors;
    push_scope(&c);
    for (int i = 0; i < root->list.len; i++) {
        check_global(&c, root->list.items[i]);
    }
    final_checks(&c);
    pop_scope(&c);
    return d->num_errors == num_errors;
}

// --- dump ---

void sema_dump(const sema_t* s, strbuf_t* sb) {
    if (s->stage == STAGE_CS) {
        sb_printf(sb, "local_size %d %d %d\n", s->local_size[0], s->local_size[1], s->local_size[2]);
    }
    if (s->early_fragment_tests) {
        sb_puts(sb, "early_fragment_tests\n");
    }
    for (int i = 0; i < s->globals.len; i++) {
        const sym_t* g = s->globals.items[i];
        sb_printf(sb, "global %s ", sema_storage_name(g->storage));
        types_put_name(sb, g->type);
        sb_printf(sb, " %.*s", STR_ARG(g->name));
        if (g->builtin) {
            sb_puts(sb, " builtin");
        }
        if (g->location >= 0) {
            sb_printf(sb, " location=%d", g->location);
        }
        if (g->binding >= 0) {
            sb_printf(sb, " binding=%d", g->binding);
        }
        if (g->set >= 0) {
            sb_printf(sb, " set=%d", g->set);
        }
        if (g->cval) {
            sb_puts(sb, " = ");
            types_put_const(sb, g->cval);
        }
        sb_putc(sb, '\n');
        const type_t* bt = g->type;
        while (bt->kind == TYPE_ARRAY) {
            bt = bt->elem;
        }
        if (bt->is_block) {
            for (int m = 0; m < bt->num_members; m++) {
                sb_puts(sb, "  member ");
                types_put_name(sb, bt->members[m].type);
                sb_printf(sb, " %.*s", STR_ARG(bt->members[m].name));
                if ((g->storage == STORAGE_UNIFORM) || (g->storage == STORAGE_BUFFER) || (g->storage == STORAGE_PUSH_CONSTANT)) {
                    sb_printf(sb, " offset=%d%s", bt->members[m].offset, bt->members[m].row_major ? " row_major" : "");
                }
                sb_putc(sb, '\n');
            }
        }
    }
    ast_dump(s->root, sb);
}
