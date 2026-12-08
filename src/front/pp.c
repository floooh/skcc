// LLM maintained
#include "front/pp.h"

#define PP_MAX_COND_DEPTH (64)
#define PP_MAX_EXPANSION_DEPTH (256)

typedef struct {
    str_t name;
    bool func;              // function-like
    int num_params;
    str_t* params;
    const token_t* body;
    int body_len;
    bool disabled;          // true while its expansion is active
    bool builtin;           // predefined, can't be changed
    src_loc_t loc;
} macro_t;

// a token source: the file tokens or one macro expansion
typedef struct {
    const token_t* toks;
    int len;
    int pos;
    int macro;              // macro to enable again when done, or -1
} source_t;

typedef struct {
    bool parent_active;
    bool active;            // tokens in this branch are output
    bool taken;             // a branch was active already
    bool seen_else;
    src_loc_t loc;
} cond_t;

// line number change from '#line', per source file
typedef struct {
    int file;
    int delta;
} line_delta_t;

typedef struct {
    arena_t* a;
    diag_t* d;
    ARR(macro_t) macros;
    ARR(line_delta_t) line_deltas;
    int file_number;        // value of __FILE__ (set by '#line N S')
    ARR(source_t) srcs;     // srcs.items[0] holds the file tokens
    int barrier;            // lowest source the current expansion can read
    cond_t conds[PP_MAX_COND_DEPTH];
    int num_conds;
    token_arr_t* out;
} pp_t;

static token_t make_tok(tok_kind_t kind, str_t text, src_loc_t loc) {
    token_t t;
    memset(&t, 0, sizeof(t));
    t.kind = (uint16_t)kind;
    t.text = text;
    t.loc = loc;
    t.flags = TOKF_SPACE;
    return t;
}

static int find_macro(const pp_t* pp, str_t name) {
    for (int i = 0; i < pp->macros.len; i++) {
        if (str_eq(pp->macros.items[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static bool is_active(const pp_t* pp) {
    SKCC_ASSERT(pp->num_conds >= 0);
    return (pp->num_conds == 0) || pp->conds[pp->num_conds - 1].active;
}

static void adjust_loc(const pp_t* pp, src_loc_t* loc) {
    for (int i = 0; i < pp->line_deltas.len; i++) {
        if (pp->line_deltas.items[i].file == loc->file) {
            loc->line += pp->line_deltas.items[i].delta;
            return;
        }
    }
}

static void set_line_delta(pp_t* pp, int file, int delta) {
    for (int i = 0; i < pp->line_deltas.len; i++) {
        if (pp->line_deltas.items[i].file == file) {
            pp->line_deltas.items[i].delta = delta;
            return;
        }
    }
    line_delta_t ld = { file, delta };
    arr_push(pp->a, &pp->line_deltas, ld);
}

static bool raw_next(pp_t* pp, token_t* out) {
    for (;;) {
        int top = pp->srcs.len - 1;
        source_t* s = &pp->srcs.items[top];
        if (s->pos < s->len) {
            *out = s->toks[s->pos++];
            if (top == 0) {
                adjust_loc(pp, &out->loc);
            }
            return true;
        }
        if (top <= pp->barrier) {
            return false;
        }
        if (s->macro >= 0) {
            pp->macros.items[s->macro].disabled = false;
        }
        pp->srcs.len--;
    }
}

// remove finished expansion sources above the barrier
static void pop_done(pp_t* pp) {
    while (pp->srcs.len - 1 > pp->barrier) {
        source_t* s = &arr_last(&pp->srcs);
        if (s->pos < s->len) {
            return;
        }
        if (s->macro >= 0) {
            pp->macros.items[s->macro].disabled = false;
        }
        pp->srcs.len--;
    }
}

static bool raw_peek(const pp_t* pp, token_t* out) {
    for (int i = pp->srcs.len - 1; i >= pp->barrier; i--) {
        const source_t* s = &pp->srcs.items[i];
        if (s->pos < s->len) {
            *out = s->toks[s->pos];
            return true;
        }
    }
    return false;
}

static bool expand_next(pp_t* pp, token_t* out);

// macro-expand a token list in isolation
static token_arr_t expand_list(pp_t* pp, const token_t* toks, int len) {
    source_t s = { toks, len, 0, -1 };
    arr_push(pp->a, &pp->srcs, s);
    int saved_barrier = pp->barrier;
    pp->barrier = pp->srcs.len - 1;
    token_arr_t res = { 0 };
    token_t t;
    while (expand_next(pp, &t)) {
        arr_push(pp->a, &res, t);
    }
    SKCC_ASSERT(pp->srcs.len - 1 == pp->barrier);
    pp->srcs.len--;
    pp->barrier = saved_barrier;
    return res;
}

typedef struct {
    int start;
    int len;
} range_t;

typedef ARR(range_t) range_arr_t;

// collect the arguments of a function-like macro call, '(' is consumed
static bool collect_args(pp_t* pp, const macro_t* m, src_loc_t loc, token_arr_t* toks, range_arr_t* args) {
    int depth = 0;
    range_t cur = { 0, 0 };
    token_t t;
    for (;;) {
        if (!raw_next(pp, &t) || (t.kind == TOK_EOF)) {
            diag_error(pp->d, loc, "unterminated call of macro '%.*s'", STR_ARG(m->name));
            return false;
        }
        if ((depth == 0) && ((t.kind == TOK_RPAREN) || (t.kind == TOK_COMMA))) {
            cur.len = toks->len - cur.start;
            arr_push(pp->a, args, cur);
            cur.start = toks->len;
            if (t.kind == TOK_RPAREN) {
                break;
            }
            continue;
        }
        if (t.kind == TOK_LPAREN) {
            depth++;
        } else if (t.kind == TOK_RPAREN) {
            depth--;
        }
        arr_push(pp->a, toks, t);
    }
    // 'M()' is a call with zero args for a macro without params
    if ((m->num_params == 0) && (args->len == 1) && (args->items[0].len == 0)) {
        args->len = 0;
    }
    if (args->len != m->num_params) {
        diag_error(pp->d, loc, "macro '%.*s' expects %d arguments, got %d", STR_ARG(m->name), m->num_params, args->len);
        return false;
    }
    return true;
}

static int param_index(const macro_t* m, const token_t* t) {
    if (t->kind != TOK_IDENT) {
        return -1;
    }
    for (int k = 0; k < m->num_params; k++) {
        if (str_eq(t->text, m->params[k])) {
            return k;
        }
    }
    return -1;
}

// paste right onto left with '##'
static bool paste(pp_t* pp, token_t* left, const token_t* right, src_loc_t loc) {
    str_t text = str_fmt(pp->a, "%.*s%.*s", STR_ARG(left->text), STR_ARG(right->text));
    diag_t tmp;
    diag_init(&tmp, pp->a);
    token_arr_t toks = { 0 };
    if (!lex_run(pp->a, &tmp, text, 0, 0, &toks) || (toks.len != 2) || (toks.items[0].kind == TOK_OTHER)) {
        diag_error(pp->d, loc, "pasting '%.*s' and '%.*s' does not give a valid token", STR_ARG(left->text), STR_ARG(right->text));
        return false;
    }
    uint16_t flags = left->flags;
    *left = toks.items[0];
    left->flags = flags & (uint16_t)~TOKF_NOEXPAND;
    left->loc = loc;
    return true;
}

// replace a macro call with the macro body (params replaced, '##' done)
static bool substitute(pp_t* pp, int mi, const token_t* call, const token_arr_t* arg_toks, const range_arr_t* args, token_arr_t* res) {
    const macro_t* m = &pp->macros.items[mi];
    int n = SKCC_MAX(m->num_params, 1);
    token_arr_t* expanded = ARENA_NEW_N(pp->a, token_arr_t, n);
    bool* is_expanded = ARENA_NEW_N(pp->a, bool, n);
    bool paste_next = false;
    for (int i = 0; i < m->body_len; i++) {
        const token_t* bt = &m->body[i];
        if (bt->kind == TOK_HASHHASH) {
            paste_next = true;
            continue;
        }
        bool before_paste = ((i + 1) < m->body_len) && (m->body[i + 1].kind == TOK_HASHHASH);
        int k = param_index(m, bt);
        SKCC_ASSERT(k < args->len);     // the caller checks the argument count
        const token_t* piece = bt;
        int piece_len = 1;
        if (k >= 0) {
            if (paste_next || before_paste) {
                // operands of '##' are not macro-expanded
                piece = arg_toks->items + args->items[k].start;
                piece_len = args->items[k].len;
            } else {
                if (!is_expanded[k]) {
                    expanded[k] = expand_list(pp, arg_toks->items + args->items[k].start, args->items[k].len);
                    is_expanded[k] = true;
                }
                piece = expanded[k].items;
                piece_len = expanded[k].len;
            }
        }
        int first = 0;
        if (paste_next && (piece_len > 0) && (res->len > 0)) {
            if (!paste(pp, &res->items[res->len - 1], &piece[0], call->loc)) {
                return false;
            }
            first = 1;
        }
        paste_next = false;
        for (int j = first; j < piece_len; j++) {
            token_t pt = piece[j];
            if ((j == 0) && (k >= 0)) {
                pt.flags = (uint16_t)((pt.flags & TOKF_NOEXPAND) | (bt->flags & TOKF_SPACE));
            }
            pt.flags &= (uint16_t)~TOKF_BOL;
            pt.loc = call->loc;
            arr_push(pp->a, res, pt);
        }
    }
    return true;
}

static bool expand_next(pp_t* pp, token_t* out) {
    for (;;) {
        token_t t;
        if (!raw_next(pp, &t)) {
            return false;
        }
        if ((t.kind != TOK_IDENT) || (t.flags & TOKF_NOEXPAND)) {
            *out = t;
            return true;
        }
        if (str_eq_cstr(t.text, "__LINE__")) {
            token_t r = make_tok(TOK_INT_LIT, str_fmt(pp->a, "%d", t.loc.line), t.loc);
            r.flags = t.flags;
            *out = r;
            return true;
        }
        if (str_eq_cstr(t.text, "__FILE__")) {
            token_t r = make_tok(TOK_INT_LIT, str_fmt(pp->a, "%d", pp->file_number), t.loc);
            r.flags = t.flags;
            *out = r;
            return true;
        }
        int mi = find_macro(pp, t.text);
        if (mi < 0) {
            *out = t;
            return true;
        }
        if (pp->macros.items[mi].disabled) {
            t.flags |= TOKF_NOEXPAND;
            *out = t;
            return true;
        }
        if (pp->srcs.len >= PP_MAX_EXPANSION_DEPTH) {
            diag_error(pp->d, t.loc, "macro expansion too deep");
            return false;
        }
        const macro_t* m = &pp->macros.items[mi];
        token_arr_t arg_toks = { 0 };
        range_arr_t args = { 0 };
        if (m->func) {
            token_t p;
            if (!raw_peek(pp, &p) || (p.kind != TOK_LPAREN)) {
                *out = t;
                return true;
            }
            raw_next(pp, &p);
            if (!collect_args(pp, m, t.loc, &arg_toks, &args)) {
                return false;
            }
        }
        token_arr_t res = { 0 };
        if (!substitute(pp, mi, &t, &arg_toks, &args, &res)) {
            return false;
        }
        if (res.len > 0) {
            // first token keeps the spacing of the macro name
            res.items[0].flags = (uint16_t)((res.items[0].flags & TOKF_NOEXPAND) | (t.flags & (TOKF_BOL | TOKF_SPACE)));
        }
        pp->macros.items[mi].disabled = true;
        source_t s = { res.items, res.len, 0, mi };
        arr_push(pp->a, &pp->srcs, s);
    }
}

// --- directives ---

// the tokens of the current directive line (after '#'), from the file source
static range_t line_range(pp_t* pp) {
    source_t* f = &pp->srcs.items[0];
    range_t r = { f->pos, 0 };
    while ((f->pos < f->len) && !(f->toks[f->pos].flags & TOKF_BOL)) {
        f->pos++;
    }
    r.len = f->pos - r.start;
    return r;
}

static bool is_predefined(const pp_t* pp, str_t name) {
    if (str_eq_cstr(name, "__LINE__") || str_eq_cstr(name, "__FILE__") || str_eq_cstr(name, "defined")) {
        return true;
    }
    int mi = find_macro(pp, name);
    return (mi >= 0) && pp->macros.items[mi].builtin;
}

static bool parse_define(pp_t* pp, const token_t* toks, int len, src_loc_t loc) {
    if ((len == 0) || (toks[0].kind != TOK_IDENT)) {
        diag_error(pp->d, loc, "#define needs a macro name");
        return false;
    }
    macro_t m;
    memset(&m, 0, sizeof(m));
    m.name = toks[0].text;
    m.loc = toks[0].loc;
    int i = 1;
    if ((i < len) && (toks[i].kind == TOK_LPAREN) && !(toks[i].flags & TOKF_SPACE)) {
        m.func = true;
        i++;
        ARR(str_t) params = { 0 };
        if ((i < len) && (toks[i].kind == TOK_RPAREN)) {
            i++;
        } else {
            for (;;) {
                if ((i >= len) || (toks[i].kind != TOK_IDENT)) {
                    diag_error(pp->d, loc, "invalid parameter list in #define '%.*s'", STR_ARG(m.name));
                    return false;
                }
                arr_push(pp->a, &params, toks[i].text);
                i++;
                if ((i < len) && (toks[i].kind == TOK_COMMA)) {
                    i++;
                } else if ((i < len) && (toks[i].kind == TOK_RPAREN)) {
                    i++;
                    break;
                } else {
                    diag_error(pp->d, loc, "invalid parameter list in #define '%.*s'", STR_ARG(m.name));
                    return false;
                }
            }
        }
        m.params = params.items;
        m.num_params = params.len;
    }
    m.body = toks + i;
    m.body_len = len - i;
    for (int k = 0; k < m.body_len; k++) {
        if (m.body[k].kind == TOK_HASH) {
            diag_error(pp->d, m.body[k].loc, "'#' (stringizing) is not supported in GLSL");
            return false;
        }
    }
    if ((m.body_len > 0) && ((m.body[0].kind == TOK_HASHHASH) || (m.body[m.body_len - 1].kind == TOK_HASHHASH))) {
        diag_error(pp->d, loc, "'##' can't be at the start or end of a macro");
        return false;
    }
    if (is_predefined(pp, m.name)) {
        diag_error(pp->d, loc, "predefined macro '%.*s' can't be changed", STR_ARG(m.name));
        return false;
    }
    int existing = find_macro(pp, m.name);
    if (existing >= 0) {
        const macro_t* e = &pp->macros.items[existing];
        bool same = (e->func == m.func) && (e->num_params == m.num_params) && (e->body_len == m.body_len);
        for (int k = 0; same && (k < m.body_len); k++) {
            same = str_eq(e->body[k].text, m.body[k].text);
        }
        for (int k = 0; same && (k < m.num_params); k++) {
            same = str_eq(e->params[k], m.params[k]);
        }
        if (!same) {
            diag_error(pp->d, loc, "macro '%.*s' redefined", STR_ARG(m.name));
            return false;
        }
        return true;
    }
    if (str_starts_with(m.name, STR("GL_"))) {
        diag_error(pp->d, loc, "macro name '%.*s' is reserved", STR_ARG(m.name));
        return false;
    }
    arr_push(pp->a, &pp->macros, m);
    return true;
}

// --- #if expressions ---

typedef struct {
    pp_t* pp;
    const token_t* toks;
    int len;
    int pos;
    bool error;
    src_loc_t loc;
} cexpr_t;

static int64_t cx_cond(cexpr_t* c);

static const token_t* cx_peek(cexpr_t* c) {
    return (c->pos < c->len) ? &c->toks[c->pos] : 0;
}

static bool cx_accept(cexpr_t* c, tok_kind_t k) {
    const token_t* t = cx_peek(c);
    if (t && (t->kind == k)) {
        c->pos++;
        return true;
    }
    return false;
}

static void cx_error(cexpr_t* c) {
    if (!c->error) {
        diag_error(c->pp->d, c->loc, "invalid #if expression");
    }
    c->error = true;
}

static bool parse_int_text(str_t s, int64_t* out) {
    int64_t v = 0;
    int i = 0;
    int base = 10;
    if ((s.len > 2) && (s.ptr[0] == '0') && ((s.ptr[1] == 'x') || (s.ptr[1] == 'X'))) {
        base = 16;
        i = 2;
    } else if ((s.len > 1) && (s.ptr[0] == '0')) {
        base = 8;
        i = 1;
    }
    for (; i < s.len; i++) {
        char ch = s.ptr[i];
        int d;
        if ((ch >= '0') && (ch <= '9')) {
            d = ch - '0';
        } else if ((ch >= 'a') && (ch <= 'f')) {
            d = ch - 'a' + 10;
        } else if ((ch >= 'A') && (ch <= 'F')) {
            d = ch - 'A' + 10;
        } else if ((ch == 'u') || (ch == 'U')) {
            break;
        } else {
            return false;
        }
        if (d >= base) {
            return false;
        }
        v = (int64_t)((uint64_t)v * (uint64_t)base + (uint64_t)d);
    }
    *out = v;
    return true;
}

static int64_t cx_primary(cexpr_t* c) {
    const token_t* t = cx_peek(c);
    if (!t) {
        cx_error(c);
        return 0;
    }
    c->pos++;
    switch (t->kind) {
        case TOK_INT_LIT:
        case TOK_UINT_LIT: {
            int64_t v = 0;
            if (!parse_int_text(t->text, &v)) {
                cx_error(c);
            }
            return v;
        }
        case TOK_IDENT:
            return 0;   // unknown identifier
        case TOK_LPAREN: {
            int64_t v = cx_cond(c);
            if (!cx_accept(c, TOK_RPAREN)) {
                cx_error(c);
            }
            return v;
        }
        case TOK_PLUS: return cx_primary(c);
        case TOK_MINUS: return -cx_primary(c);
        case TOK_TILDE: return ~cx_primary(c);
        case TOK_NOT: return !cx_primary(c);
        default:
            cx_error(c);
            return 0;
    }
}

static int binop_prec(tok_kind_t k) {
    switch (k) {
        case TOK_STAR: case TOK_SLASH: case TOK_PERCENT: return 10;
        case TOK_PLUS: case TOK_MINUS: return 9;
        case TOK_SHL: case TOK_SHR: return 8;
        case TOK_LT: case TOK_GT: case TOK_LE: case TOK_GE: return 7;
        case TOK_EQ: case TOK_NE: return 6;
        case TOK_AMP: return 5;
        case TOK_CARET: return 4;
        case TOK_PIPE: return 3;
        case TOK_AND: return 2;
        case TOK_OR: return 1;
        default: return 0;
    }
}

static int64_t cx_binary(cexpr_t* c, int min_prec) {
    int64_t lhs = cx_primary(c);
    for (;;) {
        const token_t* t = cx_peek(c);
        int prec = t ? binop_prec((tok_kind_t)t->kind) : 0;
        if ((prec == 0) || (prec < min_prec)) {
            return lhs;
        }
        c->pos++;
        int64_t rhs = cx_binary(c, prec + 1);
        switch (t->kind) {
            case TOK_STAR: lhs = lhs * rhs; break;
            case TOK_SLASH:
            case TOK_PERCENT:
                if (rhs == 0) {
                    diag_error(c->pp->d, c->loc, "division by zero in #if");
                    c->error = true;
                    lhs = 0;
                } else {
                    lhs = (t->kind == TOK_SLASH) ? (lhs / rhs) : (lhs % rhs);
                }
                break;
            case TOK_PLUS: lhs = lhs + rhs; break;
            case TOK_MINUS: lhs = lhs - rhs; break;
            case TOK_SHL: lhs = (int64_t)((uint64_t)lhs << (rhs & 63)); break;
            case TOK_SHR: lhs = lhs >> (rhs & 63); break;
            case TOK_LT: lhs = lhs < rhs; break;
            case TOK_GT: lhs = lhs > rhs; break;
            case TOK_LE: lhs = lhs <= rhs; break;
            case TOK_GE: lhs = lhs >= rhs; break;
            case TOK_EQ: lhs = lhs == rhs; break;
            case TOK_NE: lhs = lhs != rhs; break;
            case TOK_AMP: lhs = lhs & rhs; break;
            case TOK_CARET: lhs = lhs ^ rhs; break;
            case TOK_PIPE: lhs = lhs | rhs; break;
            case TOK_AND: lhs = lhs && rhs; break;
            case TOK_OR: lhs = lhs || rhs; break;
            default: SKCC_ASSERT_UNREACHABLE(); break;
        }
    }
}

static int64_t cx_cond(cexpr_t* c) {
    int64_t v = cx_binary(c, 1);
    if (cx_accept(c, TOK_QUESTION)) {
        int64_t a = cx_cond(c);
        if (!cx_accept(c, TOK_COLON)) {
            cx_error(c);
            return 0;
        }
        int64_t b = cx_cond(c);
        return v ? a : b;
    }
    return v;
}

// evaluate a #if/#elif expression, returns false on error
static bool eval_cond(pp_t* pp, const token_t* toks, int len, src_loc_t loc, bool* out) {
    // replace 'defined X' and 'defined(X)' before macro expansion
    token_arr_t pre = { 0 };
    for (int i = 0; i < len; i++) {
        if ((toks[i].kind == TOK_IDENT) && str_eq_cstr(toks[i].text, "defined")) {
            int k = i + 1;
            bool paren = (k < len) && (toks[k].kind == TOK_LPAREN);
            if (paren) {
                k++;
            }
            if ((k >= len) || (toks[k].kind != TOK_IDENT) || (paren && (((k + 1) >= len) || (toks[k + 1].kind != TOK_RPAREN)))) {
                diag_error(pp->d, loc, "invalid use of 'defined'");
                return false;
            }
            bool def = (find_macro(pp, toks[k].text) >= 0) || str_eq_cstr(toks[k].text, "__LINE__") || str_eq_cstr(toks[k].text, "__FILE__");
            arr_push(pp->a, &pre, make_tok(TOK_INT_LIT, def ? STR("1") : STR("0"), toks[i].loc));
            i = paren ? (k + 1) : k;
        } else {
            arr_push(pp->a, &pre, toks[i]);
        }
    }
    token_arr_t exp = expand_list(pp, pre.items, pre.len);
    if (exp.len == 0) {
        diag_error(pp->d, loc, "#if with no expression");
        return false;
    }
    cexpr_t c = { pp, exp.items, exp.len, 0, false, loc };
    int64_t v = cx_cond(&c);
    if (!c.error && (c.pos != c.len)) {
        cx_error(&c);
    }
    *out = (v != 0);
    return !c.error;
}

// extensions that are core in GLSL 4.50 (accepted without a message)
static const char* core_extensions[] = {
    "GL_KHR_vulkan_glsl",
    "GL_ARB_arrays_of_arrays", "GL_ARB_compute_shader", "GL_ARB_conservative_depth",
    "GL_ARB_cull_distance", "GL_ARB_derivative_control", "GL_ARB_enhanced_layouts",
    "GL_ARB_explicit_attrib_location", "GL_ARB_explicit_uniform_location",
    "GL_ARB_fragment_coord_conventions", "GL_ARB_gpu_shader5", "GL_ARB_gpu_shader_fp64",
    "GL_ARB_sample_shading", "GL_ARB_separate_shader_objects", "GL_ARB_shader_bit_encoding",
    "GL_ARB_shader_image_load_store", "GL_ARB_shader_image_size", "GL_ARB_shader_precision",
    "GL_ARB_shader_storage_buffer_object", "GL_ARB_shader_texture_image_samples",
    "GL_ARB_shading_language_420pack", "GL_ARB_shading_language_packing",
    "GL_ARB_texture_cube_map_array", "GL_ARB_texture_gather", "GL_ARB_texture_multisample",
    "GL_ARB_texture_query_levels", "GL_ARB_texture_query_lod", "GL_ARB_texture_rectangle",
    "GL_ARB_uniform_buffer_object", "GL_ARB_vertex_attrib_64bit",
};

static bool handle_extension(pp_t* pp, const token_t* args, int num_args, src_loc_t loc) {
    if ((num_args != 3) || (args[0].kind != TOK_IDENT) || (args[1].kind != TOK_COLON) || (args[2].kind != TOK_IDENT)) {
        diag_error(pp->d, loc, "invalid #extension (use: #extension name : behavior)");
        return false;
    }
    str_t ext = args[0].text;
    str_t behavior = args[2].text;
    bool require = str_eq_cstr(behavior, "require");
    bool enable = str_eq_cstr(behavior, "enable");
    if (!require && !enable && !str_eq_cstr(behavior, "warn") && !str_eq_cstr(behavior, "disable")) {
        diag_error(pp->d, loc, "unknown #extension behavior '%.*s' (must be require, enable, warn or disable)", STR_ARG(behavior));
        return false;
    }
    if (str_eq_cstr(ext, "all")) {
        if (require || enable) {
            diag_error(pp->d, loc, "'#extension all' allows only warn or disable");
            return false;
        }
        return true;
    }
    for (int i = 0; i < SKCC_COUNTOF(core_extensions); i++) {
        if (str_eq_cstr(ext, core_extensions[i])) {
            return true;
        }
    }
    if (require) {
        diag_error(pp->d, loc, "extension '%.*s' is not supported", STR_ARG(ext));
        return false;
    }
    if (enable || str_eq_cstr(behavior, "warn")) {
        diag_warning(pp->d, loc, "extension '%.*s' is not supported, ignored", STR_ARG(ext));
    }
    return true;
}

static bool handle_directive(pp_t* pp, const token_t* hash) {
    range_t r = line_range(pp);
    int len = r.len;
    if (len == 0) {
        return true;    // null directive
    }
    // copy with '#line' changes applied to the locations
    token_t* toks = ARENA_NEW_N(pp->a, token_t, len);
    memcpy(toks, pp->srcs.items[0].toks + r.start, sizeof(token_t) * (size_t)len);
    int last_raw_line = toks[len - 1].loc.line;
    for (int i = 0; i < len; i++) {
        adjust_loc(pp, &toks[i].loc);
    }
    str_t name = toks[0].text;
    src_loc_t loc = hash->loc;
    adjust_loc(pp, &loc);
    const token_t* args = toks + 1;
    int num_args = len - 1;
    cond_t* top = (pp->num_conds > 0) ? &pp->conds[pp->num_conds - 1] : 0;

    if (str_eq_cstr(name, "if") || str_eq_cstr(name, "ifdef") || str_eq_cstr(name, "ifndef")) {
        if (pp->num_conds >= PP_MAX_COND_DEPTH) {
            diag_error(pp->d, loc, "#if nesting too deep");
            return false;
        }
        cond_t c = { is_active(pp), false, false, false, loc };
        bool v = false;
        if (c.parent_active) {
            if (str_eq_cstr(name, "if")) {
                if (!eval_cond(pp, args, num_args, loc, &v)) {
                    return false;
                }
            } else {
                if ((num_args != 1) || (args[0].kind != TOK_IDENT)) {
                    diag_error(pp->d, loc, "#%.*s needs one macro name", STR_ARG(name));
                    return false;
                }
                v = find_macro(pp, args[0].text) >= 0;
                if (str_eq_cstr(name, "ifndef")) {
                    v = !v;
                }
            }
        }
        c.active = c.parent_active && v;
        c.taken = c.active;
        pp->conds[pp->num_conds++] = c;
        return true;
    }
    if (str_eq_cstr(name, "elif")) {
        if (!top || top->seen_else) {
            diag_error(pp->d, loc, "#elif without #if");
            return false;
        }
        bool v = false;
        if (top->parent_active && !top->taken) {
            if (!eval_cond(pp, args, num_args, loc, &v)) {
                return false;
            }
        }
        top->active = top->parent_active && !top->taken && v;
        top->taken = top->taken || top->active;
        return true;
    }
    if (str_eq_cstr(name, "else")) {
        if (!top || top->seen_else) {
            diag_error(pp->d, loc, "#else without #if");
            return false;
        }
        top->seen_else = true;
        top->active = top->parent_active && !top->taken;
        top->taken = true;
        return true;
    }
    if (str_eq_cstr(name, "endif")) {
        if (!top) {
            diag_error(pp->d, loc, "#endif without #if");
            return false;
        }
        pp->num_conds--;
        return true;
    }
    if (!is_active(pp)) {
        return true;
    }
    if (str_eq_cstr(name, "define")) {
        return parse_define(pp, args, num_args, loc);
    }
    if (str_eq_cstr(name, "undef")) {
        if ((num_args != 1) || (args[0].kind != TOK_IDENT)) {
            diag_error(pp->d, loc, "#undef needs one macro name");
            return false;
        }
        if (is_predefined(pp, args[0].text)) {
            diag_error(pp->d, loc, "predefined macro '%.*s' can't be changed", STR_ARG(args[0].text));
            return false;
        }
        int mi = find_macro(pp, args[0].text);
        if (mi >= 0) {
            pp->macros.items[mi] = arr_last(&pp->macros);
            pp->macros.len--;
        }
        return true;
    }
    if (str_eq_cstr(name, "error")) {
        str_t msg = STR("");
        if (num_args > 0) {
            const char* end = args[num_args - 1].text.ptr + args[num_args - 1].text.len;
            msg.ptr = args[0].text.ptr;
            msg.len = (int)(end - msg.ptr);
        }
        diag_error(pp->d, loc, "#error %.*s", STR_ARG(msg));
        return false;
    }
    if (str_eq_cstr(name, "pragma")) {
        return true;
    }
    if (str_eq_cstr(name, "extension")) {
        return handle_extension(pp, args, num_args, loc);
    }
    if (str_eq_cstr(name, "line")) {
        token_arr_t e = expand_list(pp, args, num_args);
        int64_t line = 0;
        int64_t file_number = pp->file_number;
        bool ok = (e.len >= 1) && (e.len <= 2) && (e.items[0].kind == TOK_INT_LIT) && parse_int_text(e.items[0].text, &line) && (line >= 0);
        if (ok && (e.len == 2)) {
            ok = (e.items[1].kind == TOK_INT_LIT) && parse_int_text(e.items[1].text, &file_number) && (file_number >= 0);
        }
        if (!ok) {
            diag_error(pp->d, loc, "#line needs a line number and an optional source string number");
            return false;
        }
        // the line after the directive gets the number 'line'
        set_line_delta(pp, hash->loc.file, (int)line - (last_raw_line + 1));
        pp->file_number = (int)file_number;
        return true;
    }
    if (str_eq_cstr(name, "version") || str_eq_cstr(name, "include")) {
        diag_error(pp->d, loc, "#%.*s is not allowed (skcc sets the version, use @include for includes)", STR_ARG(name));
        return false;
    }
    diag_error(pp->d, loc, "unknown preprocessor directive '#%.*s'", STR_ARG(name));
    return false;
}

static void add_builtin(pp_t* pp, const char* name, const char* value) {
    macro_t m;
    memset(&m, 0, sizeof(m));
    m.name = str_from_cstr(name);
    token_t* t = ARENA_NEW(pp->a, token_t);
    src_loc_t loc = { DIAG_FILE_SKCC, 0, 0 };
    *t = make_tok(TOK_INT_LIT, str_from_cstr(value), loc);
    m.body = t;
    m.body_len = 1;
    m.builtin = true;
    arr_push(pp->a, &pp->macros, m);
}

bool pp_run(arena_t* a, diag_t* d, const token_arr_t* in, token_arr_t* out) {
    SKCC_ASSERT((in->len > 0) && (arr_last(in).kind == TOK_EOF));
    pp_t pp;
    memset(&pp, 0, sizeof(pp));
    pp.a = a;
    pp.d = d;
    pp.out = out;
    add_builtin(&pp, "__VERSION__", "450");
    add_builtin(&pp, "GL_core_profile", "1");
    add_builtin(&pp, "VULKAN", "100");
    for (int i = 0; i < SKCC_COUNTOF(core_extensions); i++) {
        add_builtin(&pp, core_extensions[i], "1");
    }
    int num_errors = d->num_errors;
    // the file source excludes the final EOF token
    source_t file = { in->items, in->len - 1, 0, -1 };
    arr_push(a, &pp.srcs, file);
    for (;;) {
        pop_done(&pp);
        source_t* f = &pp.srcs.items[0];
        if ((pp.srcs.len == 1) && (f->pos < f->len) && (f->toks[f->pos].kind == TOK_HASH) && (f->toks[f->pos].flags & TOKF_BOL)) {
            const token_t* hash = &f->toks[f->pos++];
            // on error, go on with the next line to find more errors
            handle_directive(&pp, hash);
            continue;
        }
        if (!is_active(&pp)) {
            // skip to the next line start
            if (f->pos >= f->len) {
                break;
            }
            f->pos++;
            while ((f->pos < f->len) && !(f->toks[f->pos].flags & TOKF_BOL)) {
                f->pos++;
            }
            continue;
        }
        token_t t;
        if (!expand_next(&pp, &t)) {
            if ((pp.srcs.len == 1) && (pp.srcs.items[0].pos >= pp.srcs.items[0].len)) {
                break;
            }
            // expansion error: drop the remaining expansion sources
            while (pp.srcs.len > 1) {
                source_t* s = &arr_last(&pp.srcs);
                if (s->macro >= 0) {
                    pp.macros.items[s->macro].disabled = false;
                }
                pp.srcs.len--;
            }
            continue;
        }
        arr_push(a, out, t);
    }
    if (pp.num_conds > 0) {
        diag_error(d, pp.conds[pp.num_conds - 1].loc, "unterminated #if");
    }
    arr_push(a, out, arr_last(in));
    return d->num_errors == num_errors;
}
