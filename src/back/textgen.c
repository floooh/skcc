// LLM maintained
#include "back/textgen.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

// per-id flags
enum {
    F_FWD = (1 << 0),       // written at its single use
    F_INLINE = (1 << 1),    // written at each use
    F_TEMP = (1 << 2),      // temporary variable
    F_HOIST = (1 << 3),     // temporary declared at the function top
    F_FAR = (1 << 4),       // inline value used in another block
    F_CUSTOM = (1 << 5),
    F_SIDE = (1 << 6),
    F_LOAD = (1 << 7),
    F_MULTI = (1 << 8),     // inline value written at more than one place
};

void tg_error(tg_t* g, const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    diag_error(g->d, g->loc, "%s", buf);
    g->ok = false;
}

void tg_init(tg_t* g, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, strbuf_t* out, const tg_hooks_t* hooks, void* user) {
    memset(g, 0, sizeof(*g));
    g->a = a;
    g->d = d;
    g->loc = loc;
    g->ok = true;
    g->m = m;
    g->hooks = *hooks;
    g->user = user;
    g->out = out;
    g->bound = m->bound;
    uint32_t n = m->bound + 1;
    g->names = ARENA_NEW_N(a, str_t, n);
    g->flags = ARENA_NEW_N(a, uint16_t, n);
    g->uses = ARENA_NEW_N(a, int, n);
    g->def_block = ARENA_NEW_N(a, uint32_t, n);
    g->def_idx = ARENA_NEW_N(a, int, n);
    g->user_block = ARENA_NEW_N(a, uint32_t, n);
    g->user_idx = ARENA_NEW_N(a, int, n);
    g->blocks = ARENA_NEW_N(a, const spv_block_t*, n);
    g->block_pos = ARENA_NEW_N(a, int, n);
    memset(g->names, 0, sizeof(str_t) * n);
}

// --- module lookups ---

const spv_inst_t* tg_def(const tg_t* g, uint32_t id) {
    return spv_def(g->m, id);
}

str_t tg_string(const spv_inst_t* inst, int op_idx) {
    return (op_idx < inst->num_ops) ? str_from_cstr((const char*)&inst->ops[op_idx]) : STR("");
}

str_t tg_opname(const tg_t* g, uint32_t id) {
    for (const spv_inst_t* i = g->m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == SPV_OP_NAME) && (i->ops[0] == id)) {
            return tg_string(i, 1);
        }
    }
    return STR("");
}

str_t tg_member_name(const tg_t* g, uint32_t sid, int idx) {
    for (const spv_inst_t* i = g->m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == SPV_OP_MEMBER_NAME) && (i->ops[0] == sid) && (i->ops[1] == (uint32_t)idx)) {
            str_t s = tg_string(i, 2);
            if (s.len > 0) {
                return s;
            }
        }
    }
    return str_fmt(g->a, "_m%d", idx);
}

bool tg_deco(const tg_t* g, uint32_t id, spv_decoration_t d, uint32_t* val) {
    for (const spv_inst_t* i = g->m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_DECORATE) && (i->ops[0] == id) && (i->ops[1] == (uint32_t)d)) {
            if (val) {
                *val = (i->num_ops > 2) ? i->ops[2] : 0;
            }
            return true;
        }
    }
    return false;
}

bool tg_member_deco(const tg_t* g, uint32_t sid, int idx, spv_decoration_t d, uint32_t* val) {
    for (const spv_inst_t* i = g->m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_MEMBER_DECORATE) && (i->ops[0] == sid) && (i->ops[1] == (uint32_t)idx) && (i->ops[2] == (uint32_t)d)) {
            if (val) {
                *val = (i->num_ops > 3) ? i->ops[3] : 0;
            }
            return true;
        }
    }
    return false;
}

const spv_inst_t* tg_type(const tg_t* g, uint32_t id) {
    const spv_inst_t* i = tg_def(g, id);
    return (i && i->type) ? tg_def(g, i->type) : 0;
}

const spv_inst_t* tg_pointee(const tg_t* g, uint32_t ptr_type) {
    const spv_inst_t* t = tg_def(g, ptr_type);
    return (t && (t->op == SPV_OP_TYPE_POINTER)) ? tg_def(g, t->ops[1]) : 0;
}

const spv_inst_t* tg_scalar_type(const tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_def(g, type);
    while (t && ((t->op == SPV_OP_TYPE_VECTOR) || (t->op == SPV_OP_TYPE_MATRIX))) {
        t = tg_def(g, t->ops[0]);
    }
    return t;
}

int tg_vec_size(const tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_def(g, type);
    return (t && (t->op == SPV_OP_TYPE_VECTOR)) ? (int)t->ops[1] : 1;
}

bool tg_is_opaque(const tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_def(g, type);
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        t = tg_def(g, t->ops[0]);
    }
    return t && ((t->op == SPV_OP_TYPE_IMAGE) || (t->op == SPV_OP_TYPE_SAMPLER) || (t->op == SPV_OP_TYPE_SAMPLED_IMAGE));
}

bool tg_is_signed(const tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_scalar_type(g, type);
    return t && (t->op == SPV_OP_TYPE_INT) && (t->ops[1] != 0);
}

bool tg_is_float(const tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_scalar_type(g, type);
    return t && (t->op == SPV_OP_TYPE_FLOAT);
}

bool tg_is_const_op(uint16_t op) {
    switch (op) {
        case SPV_OP_CONSTANT:
        case SPV_OP_CONSTANT_TRUE:
        case SPV_OP_CONSTANT_FALSE:
        case SPV_OP_CONSTANT_COMPOSITE:
        case SPV_OP_CONSTANT_NULL:
        case SPV_OP_SPEC_CONSTANT:
        case SPV_OP_SPEC_CONSTANT_TRUE:
        case SPV_OP_SPEC_CONSTANT_FALSE:
        case SPV_OP_SPEC_CONSTANT_COMPOSITE:
        case SPV_OP_UNDEF:
            return true;
        default:
            return false;
    }
}

bool tg_const_u32(const tg_t* g, uint32_t id, uint32_t* out) {
    const spv_inst_t* i = tg_def(g, id);
    if (i && ((i->op == SPV_OP_CONSTANT) || (i->op == SPV_OP_SPEC_CONSTANT)) && (i->num_ops == 1)) {
        *out = i->ops[0];
        return true;
    }
    if (i && (i->op == SPV_OP_CONSTANT_NULL)) {
        *out = 0;
        return true;
    }
    return false;
}

// --- names ---

static bool name_used(const tg_t* g, str_t s) {
    for (int i = 0; i < g->used_names.len; i++) {
        if (str_eq(g->used_names.items[i], s)) {
            return true;
        }
    }
    return false;
}

static bool is_temp_name(str_t s) {
    if ((s.len < 2) || (s.ptr[0] != '_')) {
        return false;
    }
    for (int i = 1; i < s.len; i++) {
        if ((s.ptr[i] < '0') || (s.ptr[i] > '9')) {
            return false;
        }
    }
    return true;
}

void tg_fix_name(tg_t* g, uint32_t id, str_t name) {
    g->names[id] = name;
    arr_push(g->a, &g->used_names, name);
}

str_t tg_unique(tg_t* g, str_t wish, uint32_t id) {
    // "__" is reserved: collapse '_' runs
    char* buf = (char*)arena_alloc(g->a, (size_t)wish.len + 2);
    int n = 0;
    for (int i = 0; i < wish.len; i++) {
        if ((wish.ptr[i] != '_') || (n == 0) || (buf[n - 1] != '_')) {
            buf[n++] = wish.ptr[i];
        }
    }
    buf[n] = 0;
    str_t s = { buf, n };
    // "gl_" names are reserved, "_<n>" names are for temporaries
    if (str_starts_with(s, STR("gl_")) || is_temp_name(s) || (g->hooks.reserved && g->hooks.reserved(s))) {
        s = str_fmt(g->a, "%.*s%s", STR_ARG(s), str_ends_with(s, STR("_")) ? "0" : "_");
    }
    if (name_used(g, s)) {
        s = str_fmt(g->a, "%.*s%s%u", STR_ARG(s), str_ends_with(s, STR("_")) ? "" : "_", id);
    }
    arr_push(g->a, &g->used_names, s);
    return s;
}

void tg_assign_names(tg_t* g) {
    for (const spv_inst_t* i = g->m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op != SPV_OP_NAME) || (i->ops[0] > g->bound) || (g->names[i->ops[0]].len > 0)) {
            continue;
        }
        str_t s = tg_string(i, 1);
        if (s.len > 0) {
            g->names[i->ops[0]] = tg_unique(g, s, i->ops[0]);
        }
    }
}

str_t tg_name(tg_t* g, uint32_t id) {
    if (g->names[id].len == 0) {
        g->names[id] = str_fmt(g->a, "_%u", id);
    }
    return g->names[id];
}

// --- expressions ---

tg_expr_t tg_mk(str_t s, int prec) {
    tg_expr_t e = { s, prec };
    return e;
}

tg_expr_t tg_fmt(tg_t* g, int prec, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    str_t s = str_vfmt(g->a, fmt, args);
    va_end(args);
    return tg_mk(s, prec);
}

str_t tg_paren(tg_t* g, tg_expr_t e, int min_prec) {
    if (e.prec < min_prec) {
        return str_fmt(g->a, "(%.*s)", STR_ARG(e.s));
    }
    return e.s;
}

tg_expr_t tg_value(tg_t* g, uint32_t id) {
    const spv_inst_t* i = tg_def(g, id);
    if (!i) {
        tg_error(g, "internal error: no definition of id %u", id);
        return tg_mk(STR("0"), TG_PREC_PRIMARY);
    }
    if (tg_is_const_op(i->op)) {
        return g->hooks.constant(g, i);
    }
    if ((g->flags[id] & (F_FWD | F_INLINE)) && (i->op != SPV_OP_VARIABLE) && (i->op != SPV_OP_FUNCTION_PARAMETER)) {
        return g->hooks.expr(g, i);
    }
    return tg_mk(tg_name(g, id), TG_PREC_PRIMARY);
}

str_t tg_operand(tg_t* g, uint32_t id, int min_prec) {
    return tg_paren(g, tg_value(g, id), min_prec);
}

str_t tg_float_literal(tg_t* g, float f) {
    if (f != f) {
        return STR("(0.0 / 0.0)");
    }
    if ((f > 3.4028235e38f) || (f < -3.4028235e38f)) {
        return (f > 0) ? STR("(1.0 / 0.0)") : STR("(-1.0 / 0.0)");
    }
    char buf[64];
    if ((f == truncf(f)) && (fabsf(f) < 1e9f)) {
        // integral: "10.0", not "1e+01"
        snprintf(buf, sizeof(buf), "%.1f", (double)f);
        return str_dup(g->a, str_from_cstr(buf));
    }
    for (int p = 1; p <= 9; p++) {
        snprintf(buf, sizeof(buf), "%.*g", p, (double)f);
        if (strtof(buf, 0) == f) {
            break;
        }
    }
    if (!strchr(buf, '.') && !strchr(buf, 'e') && !strchr(buf, 'n') && !strchr(buf, 'i')) {
        strcat(buf, ".0");
    }
    // "1e+10" is valid as is: GLSL needs no '.' before the exponent
    return str_dup(g->a, str_from_cstr(buf));
}

// --- output ---

void tg_line(tg_t* g, const char* fmt, ...) {
    for (int i = 0; i < g->indent; i++) {
        sb_puts(g->out, "    ");
    }
    va_list args;
    va_start(args, fmt);
    sb_vprintf(g->out, fmt, args);
    va_end(args);
    sb_putc(g->out, '\n');
}

// --- analysis ---

static int kind_of(tg_t* g, const spv_inst_t* i) {
    if (g->hooks.kind) {
        int k = g->hooks.kind(g, i);
        if (k >= 0) {
            return k;
        }
    }
    const spv_inst_t* t = tg_def(g, i->type);
    if (t && (t->op == SPV_OP_TYPE_POINTER)) {
        return TG_INLINE;
    }
    if (tg_is_opaque(g, i->type)) {
        return TG_INLINE;
    }
    switch (i->op) {
        case SPV_OP_LOAD:
        case SPV_OP_IMAGE_READ:
            return TG_LOAD;
        case SPV_OP_FUNCTION_CALL:
        case SPV_OP_ATOMIC_EXCHANGE:
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE:
        case SPV_OP_ATOMIC_I_ADD:
        case SPV_OP_ATOMIC_S_MIN:
        case SPV_OP_ATOMIC_U_MIN:
        case SPV_OP_ATOMIC_S_MAX:
        case SPV_OP_ATOMIC_U_MAX:
        case SPV_OP_ATOMIC_AND:
        case SPV_OP_ATOMIC_OR:
        case SPV_OP_ATOMIC_XOR:
            return TG_SIDE;
        default:
            return TG_PURE;
    }
}

// true for instructions that may write memory
static bool writes_memory(tg_t* g, const spv_inst_t* i) {
    switch (i->op) {
        case SPV_OP_STORE:
        case SPV_OP_IMAGE_WRITE:
        case SPV_OP_CONTROL_BARRIER:
        case SPV_OP_MEMORY_BARRIER:
            return true;
        default:
            return (i->id != 0) && (g->flags[i->id] & (F_SIDE | F_CUSTOM));
    }
}

static int block_len(const spv_block_t* b) {
    int n = 0;
    for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
        n++;
    }
    return n;
}

// id operands of an instruction (idx needs room for num_ops entries)
static int operands(tg_t* g, const spv_inst_t* i, int* buf, int buf_len, int** out) {
    *out = (i->num_ops <= buf_len) ? buf : ARENA_NEW_N(g->a, int, i->num_ops);
    return spv_id_operands(i, *out);
}

static void analyze(tg_t* g, const spv_func_t* f) {
    uint32_t n = g->bound + 1;
    memset(g->flags, 0, sizeof(uint16_t) * n);
    memset(g->uses, 0, sizeof(int) * n);
    memset(g->def_block, 0, sizeof(uint32_t) * n);
    memset(g->user_block, 0, sizeof(uint32_t) * n);
    int buf[64];
    int* ix;
    int pos = 0;
    for (const spv_block_t* b = f->first; b; b = b->next) {
        g->blocks[b->label] = b;
        g->block_pos[b->label] = pos++;
        int k = 0;
        for (const spv_inst_t* i = b->insts.first; i; i = i->next, k++) {
            if (i->id) {
                g->def_block[i->id] = b->label;
                g->def_idx[i->id] = k;
            }
        }
    }
    // uses (the last user is kept)
    for (const spv_block_t* b = f->first; b; b = b->next) {
        int k = 0;
        for (const spv_inst_t* i = b->insts.first; i; i = i->next, k++) {
            int num = operands(g, i, buf, 64, &ix);
            for (int j = 0; j < num; j++) {
                uint32_t id = i->ops[ix[j]];
                if (id <= g->bound) {
                    g->uses[id]++;
                    g->user_block[id] = b->label;
                    g->user_idx[id] = k;
                }
            }
        }
    }
    // kinds
    for (const spv_block_t* b = f->first; b; b = b->next) {
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (!i->id || (i->op == SPV_OP_VARIABLE) || (i->op == SPV_OP_LABEL)) {
                continue;
            }
            static const uint16_t kind_flags[] = { F_FWD, F_FWD | F_LOAD, F_SIDE, F_INLINE, F_CUSTOM };
            int k = kind_of(g, i);
            g->flags[i->id] |= kind_flags[(k >= 0) && (k <= TG_CUSTOM) ? k : TG_PURE];
            if ((k == TG_INLINE) && (g->uses[i->id] > 1)) {
                g->flags[i->id] |= F_MULTI;
            }
        }
    }
    // inline values written in another block (F_FAR) or at more than one place (F_MULTI)
    bool changed = true;
    while (changed) {
        changed = false;
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                uint16_t uf = i->id ? g->flags[i->id] : 0;
                int num = operands(g, i, buf, 64, &ix);
                for (int j = 0; j < num; j++) {
                    uint32_t x = i->ops[ix[j]];
                    if ((x > g->bound) || !(g->flags[x] & F_INLINE)) {
                        continue;
                    }
                    uint16_t add = 0;
                    if ((g->def_block[x] != b->label) || ((uf & F_INLINE) && (uf & F_FAR))) {
                        add |= F_FAR | F_MULTI;
                    }
                    if ((uf & F_INLINE) && (uf & F_MULTI)) {
                        add |= F_MULTI;
                    }
                    if ((g->flags[x] | add) != g->flags[x]) {
                        g->flags[x] |= add;
                        changed = true;
                    }
                }
            }
        }
    }
    // forwarding: one use, in the same block, not through a multi-place inline value
    for (const spv_block_t* b = f->first; b; b = b->next) {
        int len = block_len(b);
        const spv_inst_t** insts = ARENA_NEW_N(g->a, const spv_inst_t*, len + 1);
        int* anchor = ARENA_NEW_N(g->a, int, len + 1);
        int k = 0;
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            insts[k++] = i;
        }
        for (k = 0; k < len; k++) {
            const spv_inst_t* i = insts[k];
            if (!i->id || !(g->flags[i->id] & F_FWD)) {
                continue;
            }
            bool fwd = (g->uses[i->id] == 1) && (g->user_block[i->id] == b->label);
            if (fwd) {
                const spv_inst_t* u = insts[g->user_idx[i->id]];
                fwd = !(u->id && (g->flags[u->id] & F_MULTI));
            }
            if (!fwd) {
                g->flags[i->id] &= (uint16_t)~F_FWD;
            }
        }
        // anchor: position of the statement that writes a value
        for (k = len - 1; k >= 0; k--) {
            const spv_inst_t* i = insts[k];
            anchor[k] = k;
            if (i->id && (g->flags[i->id] & (F_FWD | F_INLINE)) && !(g->flags[i->id] & F_MULTI) && (g->uses[i->id] == 1) &&
                (g->user_idx[i->id] > k)) {
                anchor[k] = anchor[g->user_idx[i->id]];
            }
        }
        // a forwarded load may not move over a memory write
        for (k = 0; k < len; k++) {
            const spv_inst_t* i = insts[k];
            if (!i->id || ((g->flags[i->id] & (F_FWD | F_LOAD)) != (F_FWD | F_LOAD))) {
                continue;
            }
            for (int j = k + 1; j < anchor[k]; j++) {
                if (writes_memory(g, insts[j])) {
                    g->flags[i->id] &= (uint16_t)~F_FWD;
                    break;
                }
            }
        }
    }
    // temporaries
    for (const spv_block_t* b = f->first; b; b = b->next) {
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (!i->id || (i->op == SPV_OP_VARIABLE) || (g->flags[i->id] & (F_FWD | F_INLINE))) {
                continue;
            }
            const spv_inst_t* t = tg_def(g, i->type);
            if (t && (t->op != SPV_OP_TYPE_VOID)) {
                g->flags[i->id] |= F_TEMP;
            }
        }
    }
    // a temporary used in another block (also through a far inline value) is declared at the top
    for (const spv_block_t* b = f->first; b; b = b->next) {
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            bool far_user = i->id && ((g->flags[i->id] & (F_INLINE | F_FAR)) == (F_INLINE | F_FAR));
            int num = operands(g, i, buf, 64, &ix);
            for (int j = 0; j < num; j++) {
                uint32_t x = i->ops[ix[j]];
                if ((x <= g->bound) && (g->flags[x] & F_TEMP) && (far_user || (g->def_block[x] != b->label))) {
                    g->flags[x] |= F_HOIST;
                }
            }
        }
    }
}

// --- statements ---

str_t tg_custom_decl(tg_t* g, const spv_inst_t* inst, str_t init) {
    str_t name = tg_name(g, inst->id);
    if (g->flags[inst->id] & F_HOIST) {
        if (init.len > 0) {
            tg_line(g, "%.*s = %.*s;", STR_ARG(name), STR_ARG(init));
        }
    } else {
        str_t d = g->hooks.decl(g, inst->type, name);
        if (init.len > 0) {
            tg_line(g, "%.*s = %.*s;", STR_ARG(d), STR_ARG(init));
        } else {
            tg_line(g, "%.*s;", STR_ARG(d));
        }
    }
    return name;
}

static void emit_inst(tg_t* g, const spv_inst_t* i) {
    switch (i->op) {
        case SPV_OP_LABEL:
        case SPV_OP_VARIABLE:
        case SPV_OP_SELECTION_MERGE:
        case SPV_OP_LOOP_MERGE:
        case SPV_OP_NOP:
            return;
        case 245:   // OpPhi
            tg_error(g, "internal error: OpPhi is not supported");
            return;
        default:
            break;
    }
    if (!i->id) {
        g->hooks.stmt(g, i);
        return;
    }
    uint16_t fl = g->flags[i->id];
    if (fl & (F_FWD | F_INLINE)) {
        return;
    }
    if (fl & F_CUSTOM) {
        g->hooks.stmt(g, i);
        return;
    }
    const spv_inst_t* t = tg_def(g, i->type);
    bool is_void = !t || (t->op == SPV_OP_TYPE_VOID);
    if (is_void || ((g->uses[i->id] == 0) && (fl & F_SIDE))) {
        tg_expr_t e = g->hooks.expr(g, i);
        tg_line(g, "%.*s;", STR_ARG(e.s));
        return;
    }
    if (g->uses[i->id] == 0) {
        return;     // unused value without side effects
    }
    tg_expr_t e = g->hooks.expr(g, i);
    tg_custom_decl(g, i, e.s);
}

static void emit_insts(tg_t* g, const spv_block_t* b) {
    for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
        if (spv_is_terminator(i->op)) {
            break;
        }
        emit_inst(g, i);
    }
}

// --- control flow ---

static void walk(tg_t* g, uint32_t label, uint32_t stop);

static void open_block(tg_t* g) {
    tg_line(g, "{");
    g->indent++;
}

static void close_block(tg_t* g) {
    g->indent--;
    tg_line(g, "}");
}

// innermost loop scope index, or -1
static int loop_scope(const tg_t* g) {
    for (int i = g->num_scopes - 1; i >= 0; i--) {
        if (g->scopes[i].is_loop) {
            return i;
        }
    }
    return -1;
}

// true when a jump to target ends the current walk (break, continue, natural end)
static bool is_exit(const tg_t* g, uint32_t target, uint32_t stop) {
    if (target == stop) {
        return true;
    }
    if (g->num_scopes > 0) {
        const tg_scope_t* s = &g->scopes[g->num_scopes - 1];
        if (target == s->merge) {
            return true;
        }
    }
    int li = loop_scope(g);
    return (li >= 0) && (target == g->scopes[li].cont);
}

// a branch to target; returns the label where the walk goes on, or 0
static uint32_t jump(tg_t* g, uint32_t target, uint32_t stop) {
    if (target == stop) {
        return 0;
    }
    if (g->num_scopes > 0) {
        const tg_scope_t* s = &g->scopes[g->num_scopes - 1];
        if (target == s->merge) {
            if (g->no_break) {
                tg_error(g, "unsupported control flow: loop exit in a continue block inside a switch");
            }
            tg_line(g, "break;");
            return 0;
        }
    }
    int li = loop_scope(g);
    if ((li >= 0) && (target == g->scopes[li].cont)) {
        // copy of the continue block, then 'continue'
        tg_scope_t s = g->scopes[li];
        if (s.cont != s.header) {
            int saved = g->num_scopes;
            bool saved_nb = g->no_break;
            g->no_break = (li != saved - 1);
            g->num_scopes = li + 1;
            walk(g, s.cont, s.header);
            g->num_scopes = saved;
            g->no_break = saved_nb;
        }
        tg_line(g, "continue;");
        return 0;
    }
    for (int i = 0; i < g->num_scopes; i++) {
        if ((target == g->scopes[i].merge) || (target == g->scopes[i].header)) {
            tg_error(g, "unsupported control flow: jump out of a nested loop or switch");
            return 0;
        }
    }
    return target;
}

static void emit_return(tg_t* g, const spv_inst_t* term) {
    if (g->is_entry && g->hooks.before_return) {
        g->hooks.before_return(g);
    }
    if (term->op == SPV_OP_RETURN_VALUE) {
        tg_expr_t e = tg_value(g, term->ops[0]);
        tg_line(g, "return %.*s;", STR_ARG(e.s));
    } else if ((g->num_scopes > 0) || (g->indent > 1)) {
        // a return at the top level of the function is its end
        tg_line(g, "return;");
    }
}

static const int* cmp_pos_tab;
static int cmp_pos(const void* a, const void* b) {
    uint32_t la = *(const uint32_t*)a;
    uint32_t lb = *(const uint32_t*)b;
    return cmp_pos_tab[la] - cmp_pos_tab[lb];
}

static void emit_switch(tg_t* g, const spv_inst_t* term, uint32_t merge) {
    uint32_t sel = term->ops[0];
    uint32_t def = term->ops[1];
    bool sgn = tg_is_signed(g, tg_def(g, sel)->type);
    tg_expr_t e = tg_value(g, sel);
    tg_line(g, "switch (%.*s)", STR_ARG(e.s));
    open_block(g);
    // distinct targets in block order
    int num = 0;
    uint32_t* targets = ARENA_NEW_N(g->a, uint32_t, (term->num_ops / 2) + 2);
    for (int k = 1; k < term->num_ops; k += 2) {
        uint32_t t = term->ops[k];
        bool found = (t == merge);
        for (int j = 0; j < num; j++) {
            found |= (targets[j] == t);
        }
        if (!found) {
            targets[num++] = t;
        }
    }
    cmp_pos_tab = g->block_pos;
    qsort(targets, (size_t)num, sizeof(uint32_t), cmp_pos);
    if (g->num_scopes >= TG_MAX_SCOPES) {
        tg_error(g, "control flow nesting is too deep");
        return;
    }
    tg_scope_t sc = { false, merge, 0, 0 };
    g->scopes[g->num_scopes++] = sc;
    bool saved_nb = g->no_break;
    g->no_break = false;
    for (int t = 0; t < num; t++) {
        for (int k = 2; k + 1 < term->num_ops; k += 2) {
            if (term->ops[k + 1] == targets[t]) {
                if (sgn) {
                    tg_line(g, "case %d:", (int32_t)term->ops[k]);
                } else {
                    tg_line(g, "case %uu:", term->ops[k]);
                }
            }
        }
        if (def == targets[t]) {
            tg_line(g, "default:");
        }
        open_block(g);
        uint32_t stop = (t + 1 < num) ? targets[t + 1] : merge;
        walk(g, targets[t], stop);
        if (t + 1 == num) {
            tg_line(g, "break;");
        }
        close_block(g);
    }
    // cases that branch to the merge need a label, else they run the default
    if (def != merge) {
        bool any = false;
        for (int k = 2; k + 1 < term->num_ops; k += 2) {
            if (term->ops[k + 1] == merge) {
                if (sgn) {
                    tg_line(g, "case %d:", (int32_t)term->ops[k]);
                } else {
                    tg_line(g, "case %uu:", term->ops[k]);
                }
                any = true;
            }
        }
        if (any) {
            open_block(g);
            tg_line(g, "break;");
            close_block(g);
        }
    }
    g->no_break = saved_nb;
    g->num_scopes--;
    close_block(g);
}

// instructions and terminator of a block; returns the next label or 0
static uint32_t block_body(tg_t* g, const spv_block_t* b, uint32_t stop) {
    emit_insts(g, b);
    const spv_inst_t* term = spv_block_terminator(b);
    if (!term) {
        tg_error(g, "internal error: block without terminator");
        return 0;
    }
    const spv_inst_t* mi = term->prev;
    uint32_t sel_merge = (mi && (mi->op == SPV_OP_SELECTION_MERGE)) ? mi->ops[0] : 0;
    switch (term->op) {
        case SPV_OP_RETURN:
        case SPV_OP_RETURN_VALUE:
            emit_return(g, term);
            return 0;
        case SPV_OP_KILL:
            tg_line(g, "discard;");
            return 0;
        case SPV_OP_UNREACHABLE:
            return 0;
        case SPV_OP_BRANCH:
            return jump(g, term->ops[0], stop);
        case SPV_OP_BRANCH_CONDITIONAL: {
            uint32_t c = term->ops[0], t = term->ops[1], f = term->ops[2];
            if (sel_merge) {
                if (t == sel_merge) {
                    tg_line(g, "if (!%.*s)", STR_ARG(tg_operand(g, c, TG_PREC_UNARY)));
                    open_block(g);
                    walk(g, f, sel_merge);
                    close_block(g);
                } else {
                    tg_expr_t e = tg_value(g, c);
                    tg_line(g, "if (%.*s)", STR_ARG(e.s));
                    open_block(g);
                    walk(g, t, sel_merge);
                    close_block(g);
                    if (f != sel_merge) {
                        tg_line(g, "else");
                        open_block(g);
                        walk(g, f, sel_merge);
                        close_block(g);
                    }
                }
                return sel_merge;
            }
            // no merge: one side leaves the construct
            bool et = (t != stop) && is_exit(g, t, stop);
            bool ef = (f != stop) && is_exit(g, f, stop);
            if (et) {
                tg_expr_t e = tg_value(g, c);
                tg_line(g, "if (%.*s)", STR_ARG(e.s));
                open_block(g);
                jump(g, t, stop);
                close_block(g);
                if (ef) {
                    tg_line(g, "else");
                    open_block(g);
                    jump(g, f, stop);
                    close_block(g);
                    return 0;
                }
                return jump(g, f, stop);
            }
            if (ef) {
                tg_line(g, "if (!%.*s)", STR_ARG(tg_operand(g, c, TG_PREC_UNARY)));
                open_block(g);
                jump(g, f, stop);
                close_block(g);
                return jump(g, t, stop);
            }
            if ((t == stop) || (f == stop)) {
                // both sides go on to the end of the construct
                return 0;
            }
            tg_error(g, "unsupported control flow: conditional branch without merge");
            return 0;
        }
        case SPV_OP_SWITCH:
            if (!sel_merge) {
                tg_error(g, "unsupported control flow: switch without merge");
                return 0;
            }
            emit_switch(g, term, sel_merge);
            return sel_merge;
        default:
            tg_error(g, "internal error: unknown terminator %s", spv_op_name(term->op));
            return 0;
    }
}

static void emit_loop(tg_t* g, const spv_block_t* b, const spv_inst_t* lm) {
    if (g->num_scopes >= TG_MAX_SCOPES) {
        tg_error(g, "control flow nesting is too deep");
        return;
    }
    uint32_t merge = lm->ops[0];
    uint32_t cont = lm->ops[1];
    tg_line(g, "for (;;)");
    open_block(g);
    tg_scope_t sc = { true, merge, cont, b->label };
    g->scopes[g->num_scopes++] = sc;
    // 'break' in a nested loop leaves that loop, also in a copied continue block
    bool saved_nb = g->no_break;
    g->no_break = false;
    uint32_t next = block_body(g, b, cont);
    walk(g, next, cont);
    if (cont != b->label) {
        walk(g, cont, b->label);
    }
    g->no_break = saved_nb;
    g->num_scopes--;
    close_block(g);
}

static void walk(tg_t* g, uint32_t label, uint32_t stop) {
    int guard = 0;
    while (label && (label != stop) && g->ok) {
        const spv_block_t* b = (label <= g->bound) ? g->blocks[label] : 0;
        if (!b || (++guard > 100000)) {
            tg_error(g, "internal error: bad branch target %u", label);
            return;
        }
        const spv_inst_t* term = spv_block_terminator(b);
        const spv_inst_t* mi = term ? term->prev : 0;
        if (mi && (mi->op == SPV_OP_LOOP_MERGE)) {
            emit_loop(g, b, mi);
            label = mi->ops[0];
            continue;
        }
        label = block_body(g, b, stop);
    }
}

void tg_function_body(tg_t* g, const spv_func_t* f, bool entry) {
    g->func = f;
    g->is_entry = entry;
    g->num_scopes = 0;
    g->no_break = false;
    analyze(g, f);
    tg_line(g, "{");
    g->indent++;
    // local variables
    for (const spv_block_t* b = f->first; b; b = b->next) {
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (i->op != SPV_OP_VARIABLE) {
                continue;
            }
            const spv_inst_t* pt = tg_def(g, i->type);
            str_t d = g->hooks.decl(g, pt->ops[1], tg_name(g, i->id));
            if (i->num_ops > 1) {
                tg_expr_t e = tg_value(g, i->ops[1]);
                tg_line(g, "%.*s = %.*s;", STR_ARG(d), STR_ARG(e.s));
            } else {
                tg_line(g, "%.*s;", STR_ARG(d));
            }
        }
    }
    // hoisted temporaries
    for (const spv_block_t* b = f->first; b; b = b->next) {
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (i->id && (g->flags[i->id] & F_HOIST)) {
                str_t d = g->hooks.decl(g, i->type, tg_name(g, i->id));
                tg_line(g, "%.*s;", STR_ARG(d));
            }
        }
    }
    if (f->first) {
        walk(g, f->first->label, 0);
    }
    g->indent--;
    tg_line(g, "}");
}
