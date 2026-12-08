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
                bool rename = !g->keep_member_names && g->hooks.reserved && g->hooks.reserved(s);
                return rename ? str_fmt(g->a, "%.*s_", STR_ARG(s)) : s;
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

bool tg_module_info(tg_t* g) {
    const spv_inst_t* ep = g->m->sections[SPV_SEC_ENTRY_POINT].first;
    if (!ep) {
        tg_error(g, "internal error: no entry point");
        return false;
    }
    g->entry = ep->ops[1];
    int k = 2;
    while ((k < ep->num_ops) && (memchr(&ep->ops[k], 0, 4) == 0)) {
        k++;
    }
    k++;
    g->iface = &ep->ops[k];
    g->num_iface = SKCC_MAX(ep->num_ops - k, 0);
    uint32_t n = g->bound + 1;
    g->used = ARENA_NEW_N(g->a, bool, n);
    memset(g->used, 0, n);
    int buf[64];
    for (const spv_func_t* f = g->m->first_func; f; f = f->next) {
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                int* ix = (i->num_ops <= 64) ? buf : ARENA_NEW_N(g->a, int, i->num_ops);
                int num = spv_id_operands(i, ix);
                for (int j = 0; j < num; j++) {
                    if (i->ops[ix[j]] < n) {
                        g->used[i->ops[ix[j]]] = true;
                    }
                }
            }
        }
    }
    return true;
}

bool tg_in_iface(const tg_t* g, uint32_t id) {
    for (int i = 0; i < g->num_iface; i++) {
        if (g->iface[i] == id) {
            return true;
        }
    }
    return false;
}

uint32_t tg_root_var(const tg_t* g, uint32_t id) {
    for (int guard = 0; guard < 64; guard++) {
        const spv_inst_t* i = tg_def(g, id);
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

const spv_inst_t* tg_strip_arrays(const tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_def(g, type);
    while (t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_RUNTIME_ARRAY))) {
        t = tg_def(g, t->ops[0]);
    }
    return t;
}

int tg_builtin(const tg_t* g, uint32_t var) {
    uint32_t b;
    return tg_deco(g, var, SPV_DECO_BUILT_IN, &b) ? (int)b : -1;
}

tg_img_ops_t tg_image_ops(tg_t* g, const spv_inst_t* i, int first) {
    tg_img_ops_t io;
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
        tg_error(g, "textureGatherOffsets is not supported by %s", g->target ? g->target : "this target");
        k++;
    }
    if (mask & SPV_IMAGE_OP_SAMPLE) {
        io.sample = i->ops[k++];
    }
    return io;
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

tg_expr_t tg_call(tg_t* g, const char* fn, const uint32_t* ids, int n) {
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%s(", fn);
    for (int k = 0; k < n; k++) {
        sb_printf(&sb, "%s%.*s", k ? ", " : "", STR_ARG(tg_value(g, ids[k]).s));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

tg_expr_t tg_call1(tg_t* g, const char* fn, uint32_t a) {
    return tg_call(g, fn, &a, 1);
}

tg_expr_t tg_call2(tg_t* g, const char* fn, uint32_t a, uint32_t b) {
    uint32_t ids[2] = { a, b };
    return tg_call(g, fn, ids, 2);
}

tg_expr_t tg_call3(tg_t* g, const char* fn, uint32_t a, uint32_t b, uint32_t c) {
    uint32_t ids[3] = { a, b, c };
    return tg_call(g, fn, ids, 3);
}

tg_expr_t tg_binop(tg_t* g, const spv_inst_t* i, const char* op, int prec) {
    str_t a = tg_operand(g, i->ops[0], prec);
    str_t b = tg_operand(g, i->ops[1], prec + 1);
    return tg_fmt(g, prec, "%.*s %s %.*s", STR_ARG(a), op, STR_ARG(b));
}

const char* tg_comp_name(uint32_t k) {
    static const char* names[] = { "x", "y", "z", "w" };
    return (k < 4) ? names[k] : "INVALID";
}

str_t tg_access(tg_t* g, str_t base, uint32_t* type, const uint32_t* idx, int n, bool literal) {
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_put(&sb, base);
    bool packed = false;
    for (int k = 0; k < n; k++) {
        const spv_inst_t* t = tg_def(g, *type);
        uint32_t v = idx[k];
        bool is_const = literal || tg_const_u32(g, idx[k], &v);
        if (t->op == SPV_OP_TYPE_STRUCT) {
            sb_printf(&sb, ".%.*s", STR_ARG(tg_member_name(g, t->id, (int)v)));
            *type = t->ops[v];
            packed = g->hooks.packed && g->hooks.packed(g, t->id, (int)v);
            continue;
        }
        if (is_const && (t->op == SPV_OP_TYPE_VECTOR) && !packed) {
            sb_printf(&sb, ".%s", tg_comp_name(v));
        } else if (is_const) {
            sb_printf(&sb, "[%u]", v);
        } else {
            str_t ix = g->hooks.index ? g->hooks.index(g, idx[k]) : tg_value(g, idx[k]).s;
            sb_printf(&sb, "[%.*s]", STR_ARG(ix));
        }
        *type = t->ops[0];
    }
    return sb_str(&sb);
}

tg_expr_t tg_shuffle(tg_t* g, const spv_inst_t* i) {
    int n0 = tg_vec_size(g, tg_def(g, i->ops[0])->type);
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
        bool identity = (num == tg_vec_size(g, tg_def(g, src)->type));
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
    sb_printf(&sb, "%.*s(", STR_ARG(g->hooks.type_name(g, i->type)));
    for (int k = 0; k < num; k++) {
        uint32_t s = i->ops[2 + k];
        bool second = (s != 0xFFFFFFFFu) && (s >= (uint32_t)n0);
        uint32_t comp = (s == 0xFFFFFFFFu) ? 0 : second ? (s - (uint32_t)n0) : s;
        sb_printf(&sb, "%s%.*s.%s", k ? ", " : "", STR_ARG(src_s[second ? 1 : 0]), tg_comp_name(comp));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

bool tg_common_expr(tg_t* g, const spv_inst_t* i, tg_expr_t* out) {
    static const struct {
        uint16_t op;
        const char* text;
        int prec;
    } binops[] = {
        { SPV_OP_I_ADD, "+", TG_PREC_ADD }, { SPV_OP_F_ADD, "+", TG_PREC_ADD }, { SPV_OP_I_SUB, "-", TG_PREC_ADD },
        { SPV_OP_F_SUB, "-", TG_PREC_ADD }, { SPV_OP_I_MUL, "*", TG_PREC_MUL }, { SPV_OP_F_MUL, "*", TG_PREC_MUL },
        { SPV_OP_VECTOR_TIMES_SCALAR, "*", TG_PREC_MUL }, { SPV_OP_MATRIX_TIMES_SCALAR, "*", TG_PREC_MUL },
        { SPV_OP_U_DIV, "/", TG_PREC_MUL }, { SPV_OP_S_DIV, "/", TG_PREC_MUL }, { SPV_OP_F_DIV, "/", TG_PREC_MUL },
        { SPV_OP_U_MOD, "%", TG_PREC_MUL }, { SPV_OP_S_REM, "%", TG_PREC_MUL }, { SPV_OP_S_MOD, "%", TG_PREC_MUL },
        { SPV_OP_LOGICAL_EQUAL, "==", TG_PREC_EQ }, { SPV_OP_I_EQUAL, "==", TG_PREC_EQ }, { SPV_OP_F_ORD_EQUAL, "==", TG_PREC_EQ },
        { SPV_OP_LOGICAL_NOT_EQUAL, "!=", TG_PREC_EQ }, { SPV_OP_I_NOT_EQUAL, "!=", TG_PREC_EQ },
        { SPV_OP_F_ORD_NOT_EQUAL, "!=", TG_PREC_EQ }, { SPV_OP_F_UNORD_NOT_EQUAL, "!=", TG_PREC_EQ },
        { SPV_OP_U_GREATER_THAN, ">", TG_PREC_REL }, { SPV_OP_S_GREATER_THAN, ">", TG_PREC_REL },
        { SPV_OP_F_ORD_GREATER_THAN, ">", TG_PREC_REL }, { SPV_OP_U_GREATER_THAN_EQUAL, ">=", TG_PREC_REL },
        { SPV_OP_S_GREATER_THAN_EQUAL, ">=", TG_PREC_REL }, { SPV_OP_F_ORD_GREATER_THAN_EQUAL, ">=", TG_PREC_REL },
        { SPV_OP_U_LESS_THAN, "<", TG_PREC_REL }, { SPV_OP_S_LESS_THAN, "<", TG_PREC_REL }, { SPV_OP_F_ORD_LESS_THAN, "<", TG_PREC_REL },
        { SPV_OP_U_LESS_THAN_EQUAL, "<=", TG_PREC_REL }, { SPV_OP_S_LESS_THAN_EQUAL, "<=", TG_PREC_REL },
        { SPV_OP_F_ORD_LESS_THAN_EQUAL, "<=", TG_PREC_REL }, { SPV_OP_LOGICAL_OR, "||", TG_PREC_LOR },
        { SPV_OP_LOGICAL_AND, "&&", TG_PREC_LAND }, { SPV_OP_SHIFT_LEFT_LOGICAL, "<<", TG_PREC_SHIFT },
        { SPV_OP_BITWISE_OR, "|", TG_PREC_BOR }, { SPV_OP_BITWISE_XOR, "^", TG_PREC_BXOR }, { SPV_OP_BITWISE_AND, "&", TG_PREC_BAND },
    };
    for (int k = 0; k < SKCC_COUNTOF(binops); k++) {
        if (binops[k].op == i->op) {
            *out = tg_binop(g, i, binops[k].text, binops[k].prec);
            return true;
        }
    }
    switch (i->op) {
        case SPV_OP_ACCESS_CHAIN: {
            uint32_t type = tg_pointee(g, tg_def(g, i->ops[0])->type)->id;
            *out = tg_mk(tg_access(g, tg_operand(g, i->ops[0], TG_PREC_POSTFIX), &type, &i->ops[1], i->num_ops - 1, false), TG_PREC_POSTFIX);
            return true;
        }
        case SPV_OP_COMPOSITE_EXTRACT: {
            uint32_t type = tg_def(g, i->ops[0])->type;
            *out = tg_mk(tg_access(g, tg_operand(g, i->ops[0], TG_PREC_POSTFIX), &type, &i->ops[1], i->num_ops - 1, true), TG_PREC_POSTFIX);
            return true;
        }
        case SPV_OP_VECTOR_EXTRACT_DYNAMIC: {
            str_t ix = g->hooks.index ? g->hooks.index(g, i->ops[1]) : tg_value(g, i->ops[1]).s;
            *out = tg_fmt(g, TG_PREC_POSTFIX, "%.*s[%.*s]", STR_ARG(tg_operand(g, i->ops[0], TG_PREC_POSTFIX)), STR_ARG(ix));
            return true;
        }
        case SPV_OP_VECTOR_SHUFFLE:
            *out = tg_shuffle(g, i);
            return true;
        case SPV_OP_COMPOSITE_CONSTRUCT:
        case SPV_OP_CONVERT_F_TO_U:
        case SPV_OP_CONVERT_F_TO_S:
        case SPV_OP_CONVERT_S_TO_F:
        case SPV_OP_CONVERT_U_TO_F:
        case SPV_OP_F_CONVERT: {
            bool ctor = (i->op == SPV_OP_COMPOSITE_CONSTRUCT);
            *out = tg_call(g, g->hooks.type_name(g, i->type).ptr, ctor ? i->ops : &i->ops[0], ctor ? i->num_ops : 1);
            return true;
        }
        case SPV_OP_COPY_OBJECT:
            *out = tg_value(g, i->ops[0]);
            return true;
        case SPV_OP_S_NEGATE:
        case SPV_OP_F_NEGATE:
        case SPV_OP_NOT:
        case SPV_OP_LOGICAL_NOT: {
            const char* op = (i->op == SPV_OP_NOT) ? "~" : (i->op == SPV_OP_LOGICAL_NOT) ? "!" : "-";
            *out = tg_fmt(g, TG_PREC_UNARY, "%s%.*s", op, STR_ARG(tg_operand(g, i->ops[0], TG_PREC_UNARY)));
            return true;
        }
        case SPV_OP_DOT:
            *out = tg_call2(g, "dot", i->ops[0], i->ops[1]);
            return true;
        case SPV_OP_ANY:
            *out = tg_call1(g, "any", i->ops[0]);
            return true;
        case SPV_OP_ALL:
            *out = tg_call1(g, "all", i->ops[0]);
            return true;
        case SPV_OP_IS_NAN:
            *out = tg_call1(g, "isnan", i->ops[0]);
            return true;
        case SPV_OP_IS_INF:
            *out = tg_call1(g, "isinf", i->ops[0]);
            return true;
        case SPV_OP_TRANSPOSE:
            *out = tg_call1(g, "transpose", i->ops[0]);
            return true;
        case SPV_OP_VARIABLE:
        case SPV_OP_FUNCTION_PARAMETER:
            *out = tg_mk(tg_name(g, i->id), TG_PREC_PRIMARY);
            return true;
        default:
            return false;
    }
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

void tg_assign(tg_t* g, str_t lhs, uint32_t type, str_t rhs) {
    const spv_inst_t* t = tg_def(g, type);
    if (!g->array_copy || !t || (t->op != SPV_OP_TYPE_ARRAY)) {
        tg_line(g, "%.*s = %.*s;", STR_ARG(lhs), STR_ARG(rhs));
        return;
    }
    // nested loops over all array dimensions
    strbuf_t sb, ix;
    sb_init(&sb, g->a);
    sb_init(&ix, g->a);
    int depth = 0;
    for (; t && (t->op == SPV_OP_TYPE_ARRAY); t = tg_def(g, t->ops[0]), depth++) {
        uint32_t n = 0;
        tg_const_u32(g, t->ops[1], &n);
        sb_printf(&sb, "for (int _i%d = 0; _i%d < %u; _i%d++) { ", depth, depth, n, depth);
        sb_printf(&ix, "[_i%d]", depth);
    }
    str_t i = sb_str(&ix);
    sb_printf(&sb, "%.*s%.*s = %.*s%.*s;", STR_ARG(lhs), STR_ARG(i), STR_ARG(rhs), STR_ARG(i));
    for (int k = 0; k < depth; k++) {
        sb_puts(&sb, " }");
    }
    tg_line(g, "%.*s", STR_ARG(sb_str(&sb)));
}

void tg_decl_init(tg_t* g, uint32_t type, str_t name, str_t init) {
    str_t d = g->hooks.decl(g, type, name);
    const spv_inst_t* t = tg_def(g, type);
    if (g->array_copy && t && (t->op == SPV_OP_TYPE_ARRAY)) {
        tg_line(g, "%.*s;", STR_ARG(d));
        tg_assign(g, name, type, init);
    } else {
        tg_line(g, "%.*s = %.*s;", STR_ARG(d), STR_ARG(init));
    }
}

str_t tg_custom_decl(tg_t* g, const spv_inst_t* inst, str_t init) {
    str_t name = tg_name(g, inst->id);
    if (g->flags[inst->id] & F_HOIST) {
        if (init.len > 0) {
            tg_assign(g, name, inst->type, init);
        }
    } else if (init.len > 0) {
        tg_decl_init(g, inst->type, name, init);
    } else {
        tg_line(g, "%.*s;", STR_ARG(g->hooks.decl(g, inst->type, name)));
    }
    return name;
}

str_t tg_shared(tg_t* g, uint32_t id, int min_prec) {
    const spv_inst_t* i = tg_def(g, id);
    if (i && (id <= g->bound) && (g->flags[id] & F_FWD) && !(g->flags[id] & F_INLINE)) {
        tg_expr_t e = g->hooks.expr(g, i);
        if (e.prec < TG_PREC_PRIMARY) {
            g->flags[id] &= (uint16_t)~F_FWD;
            g->flags[id] |= F_TEMP;
            tg_decl_init(g, i->type, tg_name(g, id), e.s);
            return tg_name(g, id);
        }
        return e.s;
    }
    return tg_operand(g, id, min_prec);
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
    SKCC_ASSERT(g->num_scopes >= 0);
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
    } else if (g->is_entry && (g->entry_ret.len > 0)) {
        tg_line(g, "return %.*s;", STR_ARG(g->entry_ret));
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

// case labels of a target: one line each, or one "case a, b, default:" line
// without fallthrough; false when there is no label
static bool case_labels(tg_t* g, const spv_inst_t* term, uint32_t target, bool sgn, bool dflt) {
    strbuf_t sb;
    sb_init(&sb, g->a);
    int n = 0;
    for (int k = 2; k + 1 < term->num_ops; k += 2) {
        if (term->ops[k + 1] != target) {
            continue;
        }
        str_t v = sgn ? str_fmt(g->a, "%d", (int32_t)term->ops[k]) : str_fmt(g->a, "%uu", term->ops[k]);
        if (g->switch_no_fallthrough) {
            sb_printf(&sb, "%s%.*s", n ? ", " : "case ", STR_ARG(v));
        } else {
            tg_line(g, "case %.*s:", STR_ARG(v));
        }
        n++;
    }
    if (dflt) {
        if (g->switch_no_fallthrough) {
            sb_puts(&sb, n ? ", default" : "default");
        } else {
            tg_line(g, "default:");
        }
        n++;
    }
    if (g->switch_no_fallthrough && (n > 0)) {
        tg_line(g, "%.*s:", STR_ARG(sb_str(&sb)));
    }
    return n > 0;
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
        case_labels(g, term, targets[t], sgn, def == targets[t]);
        open_block(g);
        // without fallthrough a case runs on into the next case's blocks
        uint32_t stop = ((t + 1 < num) && !g->switch_no_fallthrough) ? targets[t + 1] : merge;
        walk(g, targets[t], stop);
        if ((t + 1 == num) && !g->switch_no_fallthrough) {
            tg_line(g, "break;");
        }
        close_block(g);
    }
    // cases that branch to the merge need a label, else they run the default;
    // without fallthrough there must be a default
    if (case_labels(g, term, merge, sgn, (def == merge) && g->switch_no_fallthrough)) {
        open_block(g);
        if (!g->switch_no_fallthrough) {
            tg_line(g, "break;");
        }
        close_block(g);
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
            tg_line(g, "%s", g->discard ? g->discard : "discard;");
            // entry points with an output struct need a return on each path
            if (g->is_entry && (g->entry_ret.len > 0)) {
                tg_line(g, "return %.*s;", STR_ARG(g->entry_ret));
            }
            return 0;
        case SPV_OP_UNREACHABLE:
            if (g->is_entry && (g->entry_ret.len > 0) && (g->num_scopes == 0) && (g->indent <= 1)) {
                tg_line(g, "return %.*s;", STR_ARG(g->entry_ret));
            }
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
            if (i->num_ops > 1) {
                tg_decl_init(g, pt->ops[1], tg_name(g, i->id), tg_value(g, i->ops[1]).s);
            } else {
                tg_line(g, "%.*s;", STR_ARG(g->hooks.decl(g, pt->ops[1], tg_name(g, i->id))));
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
    if (entry && g->hooks.prologue) {
        g->hooks.prologue(g);
    }
    if (f->first) {
        walk(g, f->first->label, 0);
    }
    g->indent--;
    tg_line(g, "}");
}

// --- shared backend helpers ---

// true the first time a feature is reported
static bool first_report(tg_t* g, const char* feature) {
    for (int i = 0; i < g->num_reported; i++) {
        if (strcmp(g->reported[i], feature) == 0) {
            return false;
        }
    }
    if (g->num_reported < SKCC_COUNTOF(g->reported)) {
        g->reported[g->num_reported++] = feature;
    }
    return true;
}

bool tg_need(tg_t* g, const char* feature, bool ok) {
    if (ok) {
        return true;
    }
    if (first_report(g, feature)) {
        tg_error(g, "%s is not supported by %s", feature, g->target);
    }
    g->ok = false;
    return false;
}

void tg_runtime_feature(tg_t* g, const char* feature, bool ok) {
    g->lenient |= !ok;
    if (!ok && first_report(g, feature)) {
        diag_warning(g->d, g->loc, "%s is not supported by %s, writing the code anyway (the shader needs a feature that sokol_gfx checks at runtime)",
            feature, g->target);
    }
}

const char* tg_atomic_name(uint16_t op, const char* const names[8]) {
    switch (op) {
        case SPV_OP_ATOMIC_EXCHANGE: return names[0];
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE: return names[1];
        case SPV_OP_ATOMIC_I_ADD: return names[2];
        case SPV_OP_ATOMIC_S_MIN:
        case SPV_OP_ATOMIC_U_MIN: return names[3];
        case SPV_OP_ATOMIC_S_MAX:
        case SPV_OP_ATOMIC_U_MAX: return names[4];
        case SPV_OP_ATOMIC_AND: return names[5];
        case SPV_OP_ATOMIC_OR: return names[6];
        case SPV_OP_ATOMIC_XOR: return names[7];
        default: return 0;
    }
}

const char* tg_scalar_name(tg_t* g, uint32_t type, const char* const names[4]) {
    const spv_inst_t* s = tg_scalar_type(g, type);
    switch (s ? s->op : 0) {
        case SPV_OP_TYPE_BOOL: return names[0];
        case SPV_OP_TYPE_INT:
            tg_need(g, "64-bit integers", s->ops[0] != 64);
            return s->ops[1] ? names[1] : names[2];
        case SPV_OP_TYPE_FLOAT:
            tg_need(g, "double", s->ops[0] != 64);
            return names[3];
        default: return "INVALID";
    }
}

const spv_inst_t* tg_image_type(tg_t* g, uint32_t id) {
    const spv_inst_t* t = tg_type(g, id);
    return (t && (t->op == SPV_OP_TYPE_SAMPLED_IMAGE)) ? tg_def(g, t->ops[0]) : t;
}

bool tg_is_aggregate(tg_t* g, uint32_t type) {
    const spv_inst_t* t = tg_def(g, type);
    return t && ((t->op == SPV_OP_TYPE_ARRAY) || (t->op == SPV_OP_TYPE_STRUCT));
}

void tg_tex_smp(tg_t* g, uint32_t id, str_t* tex, str_t* smp) {
    const spv_inst_t* i = tg_def(g, id);
    if (i->op == SPV_OP_IMAGE) {
        i = tg_def(g, i->ops[0]);
    }
    if (i->op == SPV_OP_SAMPLED_IMAGE) {
        *tex = tg_value(g, i->ops[0]).s;
        *smp = tg_value(g, i->ops[1]).s;
    } else {
        *tex = tg_value(g, i->id).s;
        *smp = STR("INVALID");
    }
}

tg_expr_t tg_outer_product(tg_t* g, const spv_inst_t* i) {
    // column k (HLSL: row k of the transposed matrix) is a * b[k]
    str_t a = tg_shared(g, i->ops[0], TG_PREC_MUL);
    str_t b = tg_shared(g, i->ops[1], TG_PREC_POSTFIX);
    int n = tg_vec_size(g, tg_def(g, i->ops[1])->type);
    strbuf_t sb;
    sb_init(&sb, g->a);
    sb_printf(&sb, "%.*s(", STR_ARG(g->hooks.type_name(g, i->type)));
    for (int k = 0; k < n; k++) {
        sb_printf(&sb, "%s%.*s * %.*s.%s", k ? ", " : "", STR_ARG(a), STR_ARG(b), tg_comp_name((uint32_t)k));
    }
    sb_putc(&sb, ')');
    return tg_mk(sb_str(&sb), TG_PREC_POSTFIX);
}

tg_expr_t tg_shift_right(tg_t* g, const spv_inst_t* i, bool arith, const char* const names[4]) {
    uint32_t t = tg_def(g, i->ops[0])->type;
    if (tg_is_signed(g, t) == arith) {
        return tg_binop(g, i, ">>", TG_PREC_SHIFT);
    }
    // shift with the other signedness
    int n = tg_vec_size(g, t);
    str_t ns = (n > 1) ? str_fmt(g->a, "%d", n) : STR("");
    const char* to = names[((n > 1) ? 2 : 0) + (arith ? 0 : 1)];
    const char* back = names[((n > 1) ? 2 : 0) + (arith ? 1 : 0)];
    return tg_fmt(g, TG_PREC_POSTFIX, "%s%.*s(%s%.*s(%.*s) >> %.*s)", back, STR_ARG(ns), to, STR_ARG(ns), STR_ARG(tg_value(g, i->ops[0]).s),
        STR_ARG(tg_operand(g, i->ops[1], TG_PREC_SHIFT + 1)));
}

void tg_pos_fixup(tg_t* g, const char* pos, bool fixup, bool to_gl, bool flip) {
    if (fixup && to_gl) {
        tg_line(g, "%s.z = 2.0 * %s.z - %s.w;", pos, pos, pos);
    } else if (fixup) {
        tg_line(g, "%s.z = (%s.z + %s.w) * 0.5;", pos, pos, pos);
    }
    if (flip) {
        tg_line(g, "%s.y = -%s.y;", pos, pos);
    }
}

void tg_fix_resource_names(tg_t* g, const refl_bindings_t* b, const char* const* fixed, int num_fixed) {
    for (int k = 0; k < num_fixed; k++) {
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

static const tg_ext_func_t ext_funcs[] = {
        { SPV_GLSL_ROUND, 130, 300, { "round", "round", "round", "round" } },
        { SPV_GLSL_ROUND_EVEN, 130, 300, { "roundEven", "round", "rint", "round" } },
        { SPV_GLSL_TRUNC, 130, 300, { "trunc", "trunc", "trunc", "trunc" } },
        { SPV_GLSL_F_ABS, 110, 300, { "abs", "abs", "abs", "abs" } },
        { SPV_GLSL_S_ABS, 130, 300, { "abs", "abs", "abs", "abs" } },
        { SPV_GLSL_F_SIGN, 110, 300, { "sign", 0, "sign", "sign" } },
        { SPV_GLSL_S_SIGN, 130, 300, { "sign", "sign", 0, "sign" } },
        { SPV_GLSL_FLOOR, 110, 300, { "floor", "floor", "floor", "floor" } },
        { SPV_GLSL_CEIL, 110, 300, { "ceil", "ceil", "ceil", "ceil" } },
        { SPV_GLSL_FRACT, 110, 300, { "fract", "frac", "fract", "fract" } },
        { SPV_GLSL_RADIANS, 110, 300, { "radians", "radians", 0, "radians" } },
        { SPV_GLSL_DEGREES, 110, 300, { "degrees", "degrees", 0, "degrees" } },
        { SPV_GLSL_SIN, 110, 300, { "sin", "sin", "sin", "sin" } },
        { SPV_GLSL_COS, 110, 300, { "cos", "cos", "cos", "cos" } },
        { SPV_GLSL_TAN, 110, 300, { "tan", "tan", "tan", "tan" } },
        { SPV_GLSL_ASIN, 110, 300, { "asin", "asin", "asin", "asin" } },
        { SPV_GLSL_ACOS, 110, 300, { "acos", "acos", "acos", "acos" } },
        { SPV_GLSL_ATAN, 110, 300, { "atan", "atan", "atan", "atan" } },
        { SPV_GLSL_SINH, 130, 300, { "sinh", "sinh", "sinh", "sinh" } },
        { SPV_GLSL_COSH, 130, 300, { "cosh", "cosh", "cosh", "cosh" } },
        { SPV_GLSL_TANH, 130, 300, { "tanh", "tanh", "tanh", "tanh" } },
        { SPV_GLSL_ASINH, 130, 300, { "asinh", 0, "asinh", "asinh" } },
        { SPV_GLSL_ACOSH, 130, 300, { "acosh", 0, "acosh", "acosh" } },
        { SPV_GLSL_ATANH, 130, 300, { "atanh", 0, "atanh", "atanh" } },
        { SPV_GLSL_ATAN2, 110, 300, { "atan", "atan2", "atan2", "atan2" } },
        { SPV_GLSL_POW, 110, 300, { "pow", "pow", "pow", "pow" } },
        { SPV_GLSL_EXP, 110, 300, { "exp", "exp", "exp", "exp" } },
        { SPV_GLSL_LOG, 110, 300, { "log", "log", "log", "log" } },
        { SPV_GLSL_EXP2, 110, 300, { "exp2", "exp2", "exp2", "exp2" } },
        { SPV_GLSL_LOG2, 110, 300, { "log2", "log2", "log2", "log2" } },
        { SPV_GLSL_SQRT, 110, 300, { "sqrt", "sqrt", "sqrt", "sqrt" } },
        { SPV_GLSL_INVERSE_SQRT, 110, 300, { "inversesqrt", "rsqrt", "rsqrt", "inverseSqrt" } },
        { SPV_GLSL_DETERMINANT, 150, 300, { "determinant", "determinant", "determinant", "determinant" } },
        { SPV_GLSL_MATRIX_INVERSE, 140, 300, { "inverse", 0, 0, 0 } },
        { SPV_GLSL_F_MIN, 110, 300, { "min", "min", "min", "min" } },
        { SPV_GLSL_U_MIN, 130, 300, { "min", "min", "min", "min" } },
        { SPV_GLSL_S_MIN, 130, 300, { "min", "min", "min", "min" } },
        { SPV_GLSL_F_MAX, 110, 300, { "max", "max", "max", "max" } },
        { SPV_GLSL_U_MAX, 130, 300, { "max", "max", "max", "max" } },
        { SPV_GLSL_S_MAX, 130, 300, { "max", "max", "max", "max" } },
        { SPV_GLSL_F_CLAMP, 110, 300, { "clamp", "clamp", "clamp", "clamp" } },
        { SPV_GLSL_U_CLAMP, 130, 300, { "clamp", "clamp", "clamp", "clamp" } },
        { SPV_GLSL_S_CLAMP, 130, 300, { "clamp", "clamp", "clamp", "clamp" } },
        { SPV_GLSL_F_MIX, 110, 300, { "mix", "lerp", "mix", "mix" } },
        { SPV_GLSL_STEP, 110, 300, { "step", "step", "step", "step" } },
        { SPV_GLSL_SMOOTH_STEP, 110, 300, { "smoothstep", "smoothstep", "smoothstep", "smoothstep" } },
        { SPV_GLSL_LDEXP, 400, 310, { "ldexp", "ldexp", "ldexp", "ldexp" } },
        { SPV_GLSL_PACK_SNORM_4X8, 400, 310, { "packSnorm4x8", 0, "pack_float_to_snorm4x8", "pack4x8snorm" } },
        { SPV_GLSL_PACK_UNORM_4X8, 400, 310, { "packUnorm4x8", 0, "pack_float_to_unorm4x8", "pack4x8unorm" } },
        { SPV_GLSL_PACK_SNORM_2X16, 420, 300, { "packSnorm2x16", 0, "pack_float_to_snorm2x16", "pack2x16snorm" } },
        { SPV_GLSL_PACK_UNORM_2X16, 410, 300, { "packUnorm2x16", 0, "pack_float_to_unorm2x16", "pack2x16unorm" } },
        { SPV_GLSL_PACK_HALF_2X16, 420, 300, { "packHalf2x16", 0, 0, "pack2x16float" } },
        { SPV_GLSL_PACK_DOUBLE_2X32, 400, 0, { "packDouble2x32", 0, 0, 0 } },
        { SPV_GLSL_UNPACK_SNORM_2X16, 420, 300, { "unpackSnorm2x16", 0, "unpack_snorm2x16_to_float", "unpack2x16snorm" } },
        { SPV_GLSL_UNPACK_UNORM_2X16, 410, 300, { "unpackUnorm2x16", 0, "unpack_unorm2x16_to_float", "unpack2x16unorm" } },
        { SPV_GLSL_UNPACK_HALF_2X16, 420, 300, { "unpackHalf2x16", 0, 0, "unpack2x16float" } },
        { SPV_GLSL_UNPACK_SNORM_4X8, 400, 310, { "unpackSnorm4x8", 0, "unpack_snorm4x8_to_float", "unpack4x8snorm" } },
        { SPV_GLSL_UNPACK_UNORM_4X8, 400, 310, { "unpackUnorm4x8", 0, "unpack_unorm4x8_to_float", "unpack4x8unorm" } },
        { SPV_GLSL_UNPACK_DOUBLE_2X32, 400, 0, { "unpackDouble2x32", 0, 0, 0 } },
        { SPV_GLSL_LENGTH, 110, 300, { "length", "length", "length", "length" } },
        { SPV_GLSL_DISTANCE, 110, 300, { "distance", "distance", "distance", "distance" } },
        { SPV_GLSL_CROSS, 110, 300, { "cross", "cross", "cross", "cross" } },
        { SPV_GLSL_NORMALIZE, 110, 300, { "normalize", "normalize", "normalize", "normalize" } },
        { SPV_GLSL_FACE_FORWARD, 110, 300, { "faceforward", "faceforward", "faceforward", "faceForward" } },
        { SPV_GLSL_REFLECT, 110, 300, { "reflect", "reflect", "reflect", "reflect" } },
        { SPV_GLSL_REFRACT, 110, 300, { "refract", "refract", "refract", "refract" } },
        { SPV_GLSL_FIND_I_LSB, 400, 310, { "findLSB", "firstbitlow", 0, "firstTrailingBit" } },
        { SPV_GLSL_FIND_S_MSB, 400, 310, { "findMSB", "firstbithigh", 0, "firstLeadingBit" } },
        { SPV_GLSL_FIND_U_MSB, 400, 310, { "findMSB", "firstbithigh", 0, "firstLeadingBit" } },
        { SPV_GLSL_INTERPOLATE_AT_CENTROID, 400, 0, { "interpolateAtCentroid", 0, 0, 0 } },
        { SPV_GLSL_INTERPOLATE_AT_SAMPLE, 400, 0, { "interpolateAtSample", 0, 0, 0 } },
        { SPV_GLSL_INTERPOLATE_AT_OFFSET, 400, 0, { "interpolateAtOffset", 0, 0, 0 } },
        { SPV_GLSL_FMA, 0, 0, { 0, "mad", "fma", "fma" } },
};

const tg_ext_func_t* tg_ext_func(uint32_t op) {
    for (int k = 0; k < SKCC_COUNTOF(ext_funcs); k++) {
        if (ext_funcs[k].op == op) {
            return &ext_funcs[k];
        }
    }
    return 0;
}

bool tg_ext_call(tg_t* g, const spv_inst_t* i, tg_lang_t lang, tg_expr_t* out) {
    const tg_ext_func_t* f = tg_ext_func(i->ops[1]);
    if (!f || !f->name[lang]) {
        return false;
    }
    *out = tg_call(g, f->name[lang], &i->ops[2], i->num_ops - 2);
    return true;
}

tg_expr_t tg_ext_unsupported(tg_t* g, uint32_t op) {
    const tg_ext_func_t* f = tg_ext_func(op);
    bool interp = (op == SPV_GLSL_INTERPOLATE_AT_CENTROID) || (op == SPV_GLSL_INTERPOLATE_AT_SAMPLE) || (op == SPV_GLSL_INTERPOLATE_AT_OFFSET);
    tg_need(g, interp ? "interpolateAt functions" : (f && f->name[TG_LANG_GLSL]) ? f->name[TG_LANG_GLSL] : "this GLSL.std.450 function", false);
    return tg_mk(STR("0"), TG_PREC_PRIMARY);
}

str_t tg_subst(tg_t* g, const char* fmt, str_t a, str_t t) {
    strbuf_t sb;
    sb_init(&sb, g->a);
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

tg_ios_t tg_io_vars(tg_t* g, bool in, const char* prefix) {
    tg_ios_t res = { 0 };
    for (int pass = 0; pass < 2; pass++) {
        for (int loc = 0; loc < ((pass == 0) ? REFL_MAX_ATTRS : 1); loc++) {
            for (int k = 0; k < g->num_iface; k++) {
                const spv_inst_t* v = tg_def(g, g->iface[k]);
                if ((v->ops[0] == SPV_SC_INPUT) != in) {
                    continue;
                }
                tg_io_t io = { v, tg_pointee(g, v->type)->id, 0, tg_builtin(g, v->id), STR("") };
                tg_deco(g, v->id, SPV_DECO_LOCATION, &io.loc);
                if (((pass == 0) && ((io.builtin >= 0) || ((int)io.loc != loc))) || ((pass == 1) && (io.builtin < 0))) {
                    continue;
                }
                if (io.builtin >= 0) {
                    io.loc = 0;
                    io.member = (io.builtin == SPV_BUILTIN_POSITION) ? STR("gl_Position")
                              : (io.builtin == SPV_BUILTIN_FRAG_COORD) ? STR("gl_FragCoord") : tg_opname(g, v->id);
                } else {
                    if (tg_def(g, io.type)->op == SPV_OP_TYPE_STRUCT) {
                        tg_need(g, "interface blocks", false);
                        continue;
                    }
                    io.member = tg_unique(g, tg_opname(g, v->id), v->id);
                    tg_fix_name(g, v->id, str_fmt(g->a, "%s.%.*s", prefix, STR_ARG(io.member)));
                }
                arr_push(g->a, &res, io);
            }
        }
    }
    return res;
}

void tg_struct_block(tg_t* g, const char* name, str_t body) {
    if (body.len > 0) {
        tg_line(g, "struct %s", name);
        tg_line(g, "{");
        sb_put(g->out, body);
        tg_line(g, "};");
        tg_line(g, "");
    }
}

tg_expr_t tg_scalar_const(tg_t* g, const spv_inst_t* t, const uint32_t* v, const tg_lits_t* l) {
    if (t->op == SPV_OP_TYPE_FLOAT) {
        if ((t->ops[0] == 64) && l->doubles) {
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
        if (!tg_need(g, "double", t->ops[0] != 64)) {
            return tg_fmt(g, TG_PREC_PRIMARY, "0.0%s", l->float_suffix);
        }
        float f;
        memcpy(&f, v, 4);
        if (l->float_bits && (isnan(f) || isinf(f))) {
            return tg_fmt(g, TG_PREC_POSTFIX, "%s(0x%08xu)", l->float_bits, v[0]);
        }
        str_t s = tg_float_literal(g, f);
        return tg_fmt(g, ((s.ptr[0] == '-') || (s.ptr[0] == '(')) ? TG_PREC_UNARY : TG_PREC_PRIMARY, "%.*s%s", STR_ARG(s), l->float_suffix);
    }
    if (t->op == SPV_OP_TYPE_INT) {
        if (!tg_need(g, "64-bit integers", t->ops[0] != 64)) {
            return tg_fmt(g, TG_PREC_PRIMARY, "0%s", l->int_suffix);
        }
        if (t->ops[1]) {
            int32_t i = (int32_t)v[0];
            if (i == INT32_MIN) {
                return tg_mk(str_from_cstr(l->int_min), (l->int_min[0] == '(') ? TG_PREC_PRIMARY : TG_PREC_POSTFIX);
            }
            return tg_fmt(g, (i < 0) ? TG_PREC_UNARY : TG_PREC_PRIMARY, "%d%s", i, l->int_suffix);
        }
        return tg_fmt(g, TG_PREC_PRIMARY, "%uu", v[0]);
    }
    if (t->op == SPV_OP_TYPE_BOOL) {
        return tg_mk(v[0] ? STR("true") : STR("false"), TG_PREC_PRIMARY);
    }
    return tg_mk(STR("INVALID"), TG_PREC_PRIMARY);
}

bool tg_constant(tg_t* g, const spv_inst_t* i, const tg_lits_t* l, tg_expr_t* out) {
    switch (i->op) {
        case SPV_OP_CONSTANT_TRUE:
        case SPV_OP_SPEC_CONSTANT_TRUE:
            *out = tg_mk(STR("true"), TG_PREC_PRIMARY);
            return true;
        case SPV_OP_CONSTANT_FALSE:
        case SPV_OP_SPEC_CONSTANT_FALSE:
            *out = tg_mk(STR("false"), TG_PREC_PRIMARY);
            return true;
        case SPV_OP_CONSTANT:
        case SPV_OP_SPEC_CONSTANT:
            *out = tg_scalar_const(g, tg_def(g, i->type), i->ops, l);
            return true;
        case SPV_OP_CONSTANT_COMPOSITE:
        case SPV_OP_SPEC_CONSTANT_COMPOSITE:
            *out = tg_call(g, g->hooks.type_name(g, i->type).ptr, i->ops, i->num_ops);
            return true;
        default:
            return false;
    }
}
