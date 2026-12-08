// LLM maintained
#include "front/parse.h"
#include "front/types.h"

#define PARSE_MAX_DEPTH (256)

// a name in a scope: struct type names can be hidden by variables
typedef struct {
    str_t name;
    bool is_type;
} scope_name_t;

typedef struct {
    arena_t* a;
    diag_t* d;
    const token_t* toks;
    int len;
    int pos;
    bool panic;             // error reported, skip errors until resync
    int depth;
    ARR(scope_name_t) names;
    ARR(int) scopes;        // start index into names per scope
} parser_t;

// --- tokens ---

static const token_t* peek_at(const parser_t* p, int offset) {
    int i = p->pos + offset;
    return &p->toks[(i < p->len) ? i : (p->len - 1)];
}

static const token_t* peek(const parser_t* p) {
    return peek_at(p, 0);
}

static bool at(const parser_t* p, tok_kind_t k) {
    return peek(p)->kind == k;
}

static const token_t* next(parser_t* p) {
    const token_t* t = peek(p);
    if (t->kind != TOK_EOF) {
        p->pos++;
    }
    return t;
}

static bool accept(parser_t* p, tok_kind_t k) {
    if (at(p, k)) {
        next(p);
        return true;
    }
    return false;
}

static str_t tok_desc(arena_t* a, const token_t* t) {
    if (t->kind == TOK_EOF) {
        return STR("end of shader");
    }
    return str_fmt(a, "'%.*s'", STR_ARG(t->text));
}

static void error_at(parser_t* p, src_loc_t loc, const char* fmt, ...) {
    if (p->panic) {
        return;
    }
    p->panic = true;
    va_list args;
    va_start(args, fmt);
    str_t msg = str_vfmt(p->a, fmt, args);
    va_end(args);
    diag_error(p->d, loc, "%.*s", STR_ARG(msg));
}

static void error_expected(parser_t* p, const char* what) {
    const token_t* t = peek(p);
    str_t got = tok_desc(p->a, t);
    error_at(p, t->loc, "expected %s but found %.*s", what, STR_ARG(got));
}

static bool expect(parser_t* p, tok_kind_t k) {
    if (accept(p, k)) {
        return true;
    }
    error_expected(p, str_fmt(p->a, "'%s'", tok_kind_name(k)).ptr);
    return false;
}

// skip to the end of the current declaration or statement
static void resync(parser_t* p) {
    int depth = 0;
    for (;;) {
        const token_t* t = peek(p);
        if (t->kind == TOK_EOF) {
            break;
        }
        if (t->kind == TOK_LBRACE) {
            depth++;
        } else if (t->kind == TOK_RBRACE) {
            if (depth == 0) {
                break;
            }
            depth--;
            if (depth == 0) {
                next(p);
                // '};' ends a struct or block declaration
                accept(p, TOK_SEMICOLON);
                break;
            }
        } else if ((t->kind == TOK_SEMICOLON) && (depth == 0)) {
            next(p);
            break;
        }
        next(p);
    }
    p->panic = false;
}

static ast_node_t* new_node(parser_t* p, ast_kind_t kind, src_loc_t loc) {
    return ast_new(p->a, kind, loc);
}

static ast_node_t* invalid(parser_t* p) {
    return new_node(p, AST_INVALID, peek(p)->loc);
}

// --- scopes ---

static void push_scope(parser_t* p) {
    arr_push(p->a, &p->scopes, p->names.len);
}

static void pop_scope(parser_t* p) {
    SKCC_ASSERT(p->scopes.len > 0);
    p->names.len = arr_last(&p->scopes);
    p->scopes.len--;
}

static void add_name(parser_t* p, str_t name, bool is_type) {
    if (name.len > 0) {
        scope_name_t n = { name, is_type };
        arr_push(p->a, &p->names, n);
    }
}

static bool is_type_name(const parser_t* p, const token_t* t) {
    if (t->kind == TOK_KW_VOID) {
        return true;
    }
    if (t->kind != TOK_IDENT) {
        return false;
    }
    if (types_is_builtin_name(t->text) || str_eq_cstr(t->text, "atomic_uint")) {
        return true;
    }
    for (int i = p->names.len - 1; i >= 0; i--) {
        if (str_eq(p->names.items[i].name, t->text)) {
            return p->names.items[i].is_type;
        }
    }
    return false;
}

static bool enter(parser_t* p) {
    if (p->depth >= PARSE_MAX_DEPTH) {
        error_at(p, peek(p)->loc, "nesting too deep");
        return false;
    }
    p->depth++;
    return true;
}

static void leave(parser_t* p) {
    p->depth--;
}

// identifier that names a new entity
static bool expect_ident(parser_t* p, str_t* out, src_loc_t* out_loc) {
    const token_t* t = peek(p);
    if (t->kind != TOK_IDENT) {
        error_expected(p, "an identifier");
        return false;
    }
    if (lex_is_reserved_word(t->text)) {
        error_at(p, t->loc, "'%.*s' is a reserved word", STR_ARG(t->text));
        return false;
    }
    next(p);
    *out = t->text;
    if (out_loc) {
        *out_loc = t->loc;
    }
    return true;
}

// --- expressions ---

static ast_node_t* parse_expr(parser_t* p);
static ast_node_t* parse_assign(parser_t* p);
static ast_node_t* parse_ternary(parser_t* p);
static bool parse_type_spec(parser_t* p, ast_type_t* out, bool allow_struct);

static void parse_args(parser_t* p, ast_list_t* args) {
    // '(' is consumed; f(void) has no args
    if ((peek(p)->kind == TOK_KW_VOID) && (peek_at(p, 1)->kind == TOK_RPAREN)) {
        next(p);
    }
    if (!at(p, TOK_RPAREN)) {
        do {
            arr_push(p->a, args, parse_assign(p));
        } while (!p->panic && accept(p, TOK_COMMA));
    }
    expect(p, TOK_RPAREN);
}

static ast_node_t* parse_primary(parser_t* p) {
    const token_t* t = peek(p);
    switch (t->kind) {
        case TOK_INT_LIT:
        case TOK_UINT_LIT:
        case TOK_FLOAT_LIT:
        case TOK_KW_TRUE:
        case TOK_KW_FALSE: {
            next(p);
            ast_kind_t k = (t->kind == TOK_INT_LIT) ? AST_INT_LIT : (t->kind == TOK_UINT_LIT) ? AST_UINT_LIT : (t->kind == TOK_FLOAT_LIT) ? AST_FLOAT_LIT : AST_BOOL_LIT;
            ast_node_t* n = new_node(p, k, t->loc);
            n->text = t->text;
            return n;
        }
        case TOK_LPAREN: {
            next(p);
            ast_node_t* n = parse_expr(p);
            expect(p, TOK_RPAREN);
            return n;
        }
        case TOK_IDENT:
        case TOK_KW_VOID:
            if (is_type_name(p, t)) {
                ast_node_t* n = new_node(p, AST_CTOR, t->loc);
                if (!parse_type_spec(p, &n->type, false)) {
                    return n;
                }
                if (!expect(p, TOK_LPAREN)) {
                    return n;
                }
                parse_args(p, &n->list);
                return n;
            }
            if (t->kind == TOK_KW_VOID) {
                break;
            }
            if (lex_is_reserved_word(t->text)) {
                error_at(p, t->loc, "'%.*s' is a reserved word", STR_ARG(t->text));
                next(p);
                return invalid(p);
            }
            next(p);
            if (accept(p, TOK_LPAREN)) {
                ast_node_t* n = new_node(p, AST_CALL, t->loc);
                n->name = t->text;
                parse_args(p, &n->list);
                return n;
            } else {
                ast_node_t* n = new_node(p, AST_IDENT, t->loc);
                n->name = t->text;
                return n;
            }
        default:
            break;
    }
    error_expected(p, "an expression");
    return invalid(p);
}

static ast_node_t* parse_postfix(parser_t* p) {
    ast_node_t* n = parse_primary(p);
    while (!p->panic) {
        const token_t* t = peek(p);
        if (accept(p, TOK_LBRACKET)) {
            ast_node_t* idx = new_node(p, AST_INDEX, t->loc);
            idx->a = n;
            idx->b = parse_expr(p);
            expect(p, TOK_RBRACKET);
            n = idx;
        } else if (accept(p, TOK_DOT)) {
            const token_t* field = peek(p);
            if (field->kind != TOK_IDENT) {
                error_expected(p, "a field name");
                break;
            }
            next(p);
            ast_node_t* f = new_node(p, AST_FIELD, field->loc);
            f->a = n;
            f->name = field->text;
            if (accept(p, TOK_LPAREN)) {
                f->kind = AST_METHOD;
                parse_args(p, &f->list);
            }
            n = f;
        } else if ((t->kind == TOK_INC) || (t->kind == TOK_DEC)) {
            next(p);
            ast_node_t* u = new_node(p, AST_POSTFIX, t->loc);
            u->op = t->kind;
            u->a = n;
            n = u;
        } else {
            break;
        }
    }
    return n;
}

static ast_node_t* parse_unary(parser_t* p) {
    const token_t* t = peek(p);
    switch (t->kind) {
        case TOK_PLUS:
        case TOK_MINUS:
        case TOK_NOT:
        case TOK_TILDE:
        case TOK_INC:
        case TOK_DEC: {
            if (!enter(p)) {
                return invalid(p);
            }
            next(p);
            ast_node_t* n = new_node(p, AST_UNARY, t->loc);
            n->op = t->kind;
            n->a = parse_unary(p);
            leave(p);
            return n;
        }
        default:
            return parse_postfix(p);
    }
}

static int binary_prec(tok_kind_t k) {
    switch (k) {
        case TOK_OR: return 1;
        case TOK_XOR: return 2;
        case TOK_AND: return 3;
        case TOK_PIPE: return 4;
        case TOK_CARET: return 5;
        case TOK_AMP: return 6;
        case TOK_EQ: case TOK_NE: return 7;
        case TOK_LT: case TOK_GT: case TOK_LE: case TOK_GE: return 8;
        case TOK_SHL: case TOK_SHR: return 9;
        case TOK_PLUS: case TOK_MINUS: return 10;
        case TOK_STAR: case TOK_SLASH: case TOK_PERCENT: return 11;
        default: return 0;
    }
}

static ast_node_t* parse_binary(parser_t* p, int min_prec) {
    ast_node_t* lhs = parse_unary(p);
    while (!p->panic) {
        const token_t* t = peek(p);
        int prec = binary_prec((tok_kind_t)t->kind);
        if ((prec == 0) || (prec < min_prec)) {
            break;
        }
        next(p);
        ast_node_t* n = new_node(p, AST_BINARY, t->loc);
        n->op = t->kind;
        n->a = lhs;
        n->b = parse_binary(p, prec + 1);
        lhs = n;
    }
    return lhs;
}

static ast_node_t* parse_ternary(parser_t* p) {
    ast_node_t* cond = parse_binary(p, 1);
    const token_t* t = peek(p);
    if (!p->panic && accept(p, TOK_QUESTION)) {
        if (!enter(p)) {
            return cond;
        }
        ast_node_t* n = new_node(p, AST_TERNARY, t->loc);
        n->a = cond;
        n->b = parse_expr(p);
        expect(p, TOK_COLON);
        n->c = parse_assign(p);
        leave(p);
        return n;
    }
    return cond;
}

static bool is_assign_op(tok_kind_t k) {
    switch (k) {
        case TOK_ASSIGN: case TOK_PLUS_ASSIGN: case TOK_MINUS_ASSIGN: case TOK_STAR_ASSIGN:
        case TOK_SLASH_ASSIGN: case TOK_PERCENT_ASSIGN: case TOK_SHL_ASSIGN: case TOK_SHR_ASSIGN:
        case TOK_AMP_ASSIGN: case TOK_PIPE_ASSIGN: case TOK_CARET_ASSIGN:
            return true;
        default:
            return false;
    }
}

static ast_node_t* parse_assign(parser_t* p) {
    ast_node_t* lhs = parse_ternary(p);
    const token_t* t = peek(p);
    if (!p->panic && is_assign_op((tok_kind_t)t->kind)) {
        if (!enter(p)) {
            return lhs;
        }
        next(p);
        ast_node_t* n = new_node(p, AST_ASSIGN, t->loc);
        n->op = t->kind;
        n->a = lhs;
        n->b = parse_assign(p);
        leave(p);
        return n;
    }
    return lhs;
}

static ast_node_t* parse_expr(parser_t* p) {
    if (!enter(p)) {
        return invalid(p);
    }
    ast_node_t* lhs = parse_assign(p);
    while (!p->panic && at(p, TOK_COMMA)) {
        const token_t* t = next(p);
        ast_node_t* n = new_node(p, AST_COMMA, t->loc);
        n->a = lhs;
        n->b = parse_assign(p);
        lhs = n;
    }
    leave(p);
    return lhs;
}

static ast_node_t* parse_initializer(parser_t* p) {
    const token_t* t = peek(p);
    if (!accept(p, TOK_LBRACE)) {
        return parse_assign(p);
    }
    if (!enter(p)) {
        return invalid(p);
    }
    ast_node_t* n = new_node(p, AST_INIT_LIST, t->loc);
    do {
        if (at(p, TOK_RBRACE) && (n->list.len > 0)) {
            break;  // trailing comma
        }
        arr_push(p->a, &n->list, parse_initializer(p));
    } while (!p->panic && accept(p, TOK_COMMA));
    expect(p, TOK_RBRACE);
    leave(p);
    return n;
}

// --- types and qualifiers ---

static void parse_array(parser_t* p, ast_array_t* arr) {
    while (!p->panic && accept(p, TOK_LBRACKET)) {
        ast_node_t* size = 0;
        if (!at(p, TOK_RBRACKET)) {
            size = parse_ternary(p);
        }
        arr_push(p->a, &arr->dims, size);
        expect(p, TOK_RBRACKET);
    }
}

static bool is_qualifier(tok_kind_t k) {
    switch (k) {
        case TOK_KW_CONST: case TOK_KW_IN: case TOK_KW_OUT: case TOK_KW_INOUT: case TOK_KW_UNIFORM:
        case TOK_KW_BUFFER: case TOK_KW_SHARED: case TOK_KW_FLAT: case TOK_KW_SMOOTH:
        case TOK_KW_NOPERSPECTIVE: case TOK_KW_CENTROID: case TOK_KW_SAMPLE: case TOK_KW_PATCH:
        case TOK_KW_READONLY: case TOK_KW_WRITEONLY: case TOK_KW_COHERENT: case TOK_KW_VOLATILE:
        case TOK_KW_RESTRICT: case TOK_KW_HIGHP: case TOK_KW_MEDIUMP: case TOK_KW_LOWP:
        case TOK_KW_INVARIANT: case TOK_KW_PRECISE: case TOK_KW_LAYOUT:
        case TOK_KW_ATTRIBUTE: case TOK_KW_VARYING: case TOK_KW_SUBROUTINE:
            return true;
        default:
            return false;
    }
}

static uint32_t qual_bit(tok_kind_t k) {
    switch (k) {
        case TOK_KW_CONST: return QUAL_CONST;
        case TOK_KW_IN: return QUAL_IN;
        case TOK_KW_OUT: return QUAL_OUT;
        case TOK_KW_INOUT: return QUAL_INOUT;
        case TOK_KW_UNIFORM: return QUAL_UNIFORM;
        case TOK_KW_BUFFER: return QUAL_BUFFER;
        case TOK_KW_SHARED: return QUAL_SHARED;
        case TOK_KW_FLAT: return QUAL_FLAT;
        case TOK_KW_SMOOTH: return QUAL_SMOOTH;
        case TOK_KW_NOPERSPECTIVE: return QUAL_NOPERSPECTIVE;
        case TOK_KW_CENTROID: return QUAL_CENTROID;
        case TOK_KW_SAMPLE: return QUAL_SAMPLE;
        case TOK_KW_PATCH: return QUAL_PATCH;
        case TOK_KW_READONLY: return QUAL_READONLY;
        case TOK_KW_WRITEONLY: return QUAL_WRITEONLY;
        case TOK_KW_COHERENT: return QUAL_COHERENT;
        case TOK_KW_VOLATILE: return QUAL_VOLATILE;
        case TOK_KW_RESTRICT: return QUAL_RESTRICT;
        case TOK_KW_HIGHP: return QUAL_HIGHP;
        case TOK_KW_MEDIUMP: return QUAL_MEDIUMP;
        case TOK_KW_LOWP: return QUAL_LOWP;
        case TOK_KW_INVARIANT: return QUAL_INVARIANT;
        case TOK_KW_PRECISE: return QUAL_PRECISE;
        default: return 0;
    }
}

static void parse_layout(parser_t* p, ast_quals_t* q) {
    // 'layout' is consumed
    if (!expect(p, TOK_LPAREN)) {
        return;
    }
    do {
        const token_t* t = peek(p);
        ast_layout_t l;
        memset(&l, 0, sizeof(l));
        l.loc = t->loc;
        if (t->kind == TOK_IDENT) {
            l.name = t->text;
        } else if (t->kind == TOK_KW_SHARED) {
            l.name = STR("shared");
        } else {
            error_expected(p, "a layout qualifier name");
            return;
        }
        next(p);
        if (accept(p, TOK_ASSIGN)) {
            l.value = parse_ternary(p);
        }
        arr_push(p->a, &q->layout, l);
    } while (!p->panic && accept(p, TOK_COMMA));
    expect(p, TOK_RPAREN);
}

// returns true when at least one qualifier was found
static bool parse_quals(parser_t* p, ast_quals_t* q) {
    bool found = false;
    while (!p->panic && is_qualifier((tok_kind_t)peek(p)->kind)) {
        const token_t* t = next(p);
        found = true;
        switch (t->kind) {
            case TOK_KW_LAYOUT:
                parse_layout(p, q);
                break;
            case TOK_KW_ATTRIBUTE:
                error_at(p, t->loc, "'attribute' is not available in GLSL 4.50 core (use 'in')");
                break;
            case TOK_KW_VARYING:
                error_at(p, t->loc, "'varying' is not available in GLSL 4.50 core (use 'in' or 'out')");
                break;
            case TOK_KW_SUBROUTINE:
                error_at(p, t->loc, "subroutines are not available in Vulkan GLSL");
                break;
            default:
                q->flags |= qual_bit((tok_kind_t)t->kind);
                break;
        }
    }
    return found;
}

static bool is_decl_start(const parser_t* p);
static void parse_statement_list(parser_t* p, ast_list_t* list);

static void parse_member_list(parser_t* p, ast_list_t* members) {
    // '{' is consumed
    while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
        ast_quals_t quals;
        memset(&quals, 0, sizeof(quals));
        parse_quals(p, &quals);
        ast_type_t type;
        if (!p->panic && parse_type_spec(p, &type, true)) {
            do {
                ast_node_t* m = new_node(p, AST_VAR_DECL, peek(p)->loc);
                m->quals = quals;
                m->type = type;
                if (!expect_ident(p, &m->name, &m->loc)) {
                    break;
                }
                parse_array(p, &m->array);
                if (at(p, TOK_ASSIGN)) {
                    error_at(p, peek(p)->loc, "struct and block members can't have initializers");
                    break;
                }
                arr_push(p->a, members, m);
            } while (!p->panic && accept(p, TOK_COMMA));
            if (!p->panic) {
                expect(p, TOK_SEMICOLON);
            }
        }
        if (p->panic) {
            resync(p);
        }
    }
    expect(p, TOK_RBRACE);
}

static ast_node_t* parse_struct_spec(parser_t* p) {
    const token_t* kw = next(p);   // 'struct'
    ast_node_t* n = new_node(p, AST_STRUCT, kw->loc);
    if (at(p, TOK_IDENT)) {
        expect_ident(p, &n->name, &n->loc);
    }
    if (!expect(p, TOK_LBRACE)) {
        return n;
    }
    parse_member_list(p, &n->list);
    if (n->list.len == 0) {
        error_at(p, n->loc, "struct needs at least one member");
    }
    // the struct name is visible after the closing brace
    add_name(p, n->name, true);
    return n;
}

static bool parse_type_spec(parser_t* p, ast_type_t* out, bool allow_struct) {
    memset(out, 0, sizeof(*out));
    const token_t* t = peek(p);
    out->loc = t->loc;
    if (t->kind == TOK_KW_STRUCT) {
        if (!allow_struct) {
            error_at(p, t->loc, "struct definition not allowed here");
            return false;
        }
        ast_node_t* s = parse_struct_spec(p);
        out->name = s->name;
        out->struct_def = s;
    } else if (is_type_name(p, t)) {
        if (str_eq_cstr(t->text, "atomic_uint")) {
            error_at(p, t->loc, "atomic_uint is not available in Vulkan GLSL");
            return false;
        }
        next(p);
        out->name = t->text;
    } else if (t->kind == TOK_IDENT) {
        error_at(p, t->loc, "unknown type '%.*s'", STR_ARG(t->text));
        return false;
    } else {
        error_expected(p, "a type");
        return false;
    }
    parse_array(p, &out->array);
    return !p->panic;
}

// --- declarations ---

static bool is_decl_start(const parser_t* p) {
    const token_t* t = peek(p);
    if ((t->kind == TOK_KW_STRUCT) || (t->kind == TOK_KW_PRECISION) || is_qualifier((tok_kind_t)t->kind)) {
        return true;
    }
    bool type = is_type_name(p, t);
    if (!type && (t->kind != TOK_IDENT)) {
        return false;
    }
    int i = 1;
    if (type) {
        // skip type-level array dims: T[...][...]
        while (peek_at(p, i)->kind == TOK_LBRACKET) {
            int depth = 0;
            do {
                tok_kind_t k = (tok_kind_t)peek_at(p, i)->kind;
                if (k == TOK_LBRACKET) {
                    depth++;
                } else if (k == TOK_RBRACKET) {
                    depth--;
                } else if (k == TOK_EOF) {
                    return false;
                }
                i++;
            } while (depth > 0);
        }
    }
    tok_kind_t k = (tok_kind_t)peek_at(p, i)->kind;
    if (type) {
        return (k == TOK_IDENT) || (k == TOK_SEMICOLON);
    }
    // 'Foo bar' with an unknown type Foo: parse as a declaration for a good error
    return k == TOK_IDENT;
}

static ast_node_t* parse_function(parser_t* p, const ast_quals_t* quals, const ast_type_t* ret, str_t name, src_loc_t loc, bool global) {
    // '(' is next
    ast_node_t* f = new_node(p, AST_FUNC, loc);
    f->quals = *quals;
    f->type = *ret;
    f->name = name;
    next(p);
    push_scope(p);
    if ((peek(p)->kind == TOK_KW_VOID) && (peek_at(p, 1)->kind == TOK_RPAREN)) {
        next(p);
    }
    if (!at(p, TOK_RPAREN)) {
        do {
            ast_node_t* prm = new_node(p, AST_PARAM, peek(p)->loc);
            parse_quals(p, &prm->quals);
            if (p->panic || !parse_type_spec(p, &prm->type, false)) {
                break;
            }
            if (at(p, TOK_IDENT)) {
                expect_ident(p, &prm->name, &prm->loc);
                parse_array(p, &prm->array);
                add_name(p, prm->name, false);
            }
            arr_push(p->a, &f->list, prm);
        } while (!p->panic && accept(p, TOK_COMMA));
    }
    if (!p->panic) {
        expect(p, TOK_RPAREN);
    }
    if (!p->panic && at(p, TOK_LBRACE)) {
        if (!global) {
            error_at(p, peek(p)->loc, "function definitions are only allowed at global scope");
        } else {
            const token_t* lb = next(p);
            ast_node_t* body = new_node(p, AST_BLOCK, lb->loc);
            parse_statement_list(p, &body->list);
            f->b = body;
        }
    } else if (!p->panic) {
        expect(p, TOK_SEMICOLON);
    }
    pop_scope(p);
    return f;
}

static void parse_iface_block(parser_t* p, const ast_quals_t* quals, ast_list_t* out) {
    const token_t* t = peek(p);
    ast_node_t* n = new_node(p, AST_IFACE_BLOCK, t->loc);
    n->quals = *quals;
    expect_ident(p, &n->name, &n->loc);
    next(p);    // '{'
    parse_member_list(p, &n->list);
    if (!p->panic && at(p, TOK_IDENT)) {
        expect_ident(p, &n->inst, 0);
        parse_array(p, &n->inst_array);
        add_name(p, n->inst, false);
    }
    if (!p->panic) {
        expect(p, TOK_SEMICOLON);
    }
    arr_push(p->a, out, n);
}

// a declaration at global or function scope, adds nodes to out
static void parse_declaration(parser_t* p, ast_list_t* out, bool global) {
    const token_t* start = peek(p);
    if (accept(p, TOK_KW_PRECISION)) {
        ast_node_t* n = new_node(p, AST_PRECISION, start->loc);
        parse_quals(p, &n->quals);
        if (!(n->quals.flags & (QUAL_HIGHP | QUAL_MEDIUMP | QUAL_LOWP)) || (n->quals.flags & ~(uint32_t)(QUAL_HIGHP | QUAL_MEDIUMP | QUAL_LOWP)) || (n->quals.layout.len > 0)) {
            error_at(p, start->loc, "precision statement needs one precision qualifier (highp, mediump, lowp)");
            return;
        }
        if (parse_type_spec(p, &n->type, false) && expect(p, TOK_SEMICOLON)) {
            arr_push(p->a, out, n);
        }
        return;
    }
    ast_quals_t quals;
    memset(&quals, 0, sizeof(quals));
    bool has_quals = parse_quals(p, &quals);
    if (p->panic) {
        return;
    }
    if (has_quals && accept(p, TOK_SEMICOLON)) {
        ast_node_t* n = new_node(p, AST_LAYOUT_DEFAULT, start->loc);
        n->quals = quals;
        arr_push(p->a, out, n);
        return;
    }
    const token_t* t = peek(p);
    if (has_quals && (t->kind == TOK_IDENT) && !is_type_name(p, t) && (peek_at(p, 1)->kind != TOK_IDENT)) {
        if (peek_at(p, 1)->kind == TOK_LBRACE) {
            parse_iface_block(p, &quals, out);
            return;
        }
        // qualifier-only redeclaration: invariant a, b;
        do {
            ast_node_t* n = new_node(p, AST_REDECL, peek(p)->loc);
            n->quals = quals;
            if (!expect_ident(p, &n->name, &n->loc)) {
                return;
            }
            arr_push(p->a, out, n);
        } while (accept(p, TOK_COMMA));
        expect(p, TOK_SEMICOLON);
        return;
    }
    ast_type_t type;
    if (!parse_type_spec(p, &type, true)) {
        return;
    }
    if (type.struct_def && (type.name.len > 0)) {
        // named struct: declare it, declarators use the name
        arr_push(p->a, out, type.struct_def);
        type.struct_def = 0;
    }
    if (accept(p, TOK_SEMICOLON)) {
        // struct definition or empty declaration
        return;
    }
    str_t name;
    src_loc_t name_loc;
    if (!expect_ident(p, &name, &name_loc)) {
        return;
    }
    if (at(p, TOK_LPAREN)) {
        arr_push(p->a, out, parse_function(p, &quals, &type, name, name_loc, global));
        return;
    }
    for (;;) {
        ast_node_t* v = new_node(p, AST_VAR_DECL, name_loc);
        v->quals = quals;
        v->type = type;
        v->name = name;
        parse_array(p, &v->array);
        if (!p->panic && accept(p, TOK_ASSIGN)) {
            v->a = parse_initializer(p);
        }
        add_name(p, name, false);
        arr_push(p->a, out, v);
        if (p->panic || !accept(p, TOK_COMMA)) {
            break;
        }
        if (!expect_ident(p, &name, &name_loc)) {
            return;
        }
    }
    if (!p->panic) {
        expect(p, TOK_SEMICOLON);
    }
}

// --- statements ---

static ast_node_t* parse_statement(parser_t* p);

// statements until '}' (consumed)
static void parse_statement_list(parser_t* p, ast_list_t* list) {
    while (!at(p, TOK_RBRACE) && !at(p, TOK_EOF)) {
        int pos = p->pos;
        ast_node_t* s = parse_statement(p);
        if (s) {
            arr_push(p->a, list, s);
        }
        if (p->panic) {
            resync(p);
        }
        if (p->pos == pos) {
            next(p);    // always make progress
        }
    }
    expect(p, TOK_RBRACE);
}

// statement in its own scope (bodies of if, loops)
static ast_node_t* parse_scoped_statement(parser_t* p) {
    push_scope(p);
    ast_node_t* s = parse_statement(p);
    pop_scope(p);
    return s;
}

// condition of while/for: expression or 'type name = initializer'
static ast_node_t* parse_condition(parser_t* p) {
    if (!is_decl_start(p)) {
        return parse_expr(p);
    }
    ast_node_t* v = new_node(p, AST_VAR_DECL, peek(p)->loc);
    parse_quals(p, &v->quals);
    if (p->panic || !parse_type_spec(p, &v->type, false) || !expect_ident(p, &v->name, &v->loc)) {
        return v;
    }
    if (!expect(p, TOK_ASSIGN)) {
        return v;
    }
    v->a = parse_initializer(p);
    add_name(p, v->name, false);
    return v;
}

static ast_node_t* parse_statement(parser_t* p) {
    if (!enter(p)) {
        return invalid(p);
    }
    const token_t* t = peek(p);
    ast_node_t* n = 0;
    switch (t->kind) {
        case TOK_LBRACE:
            next(p);
            n = new_node(p, AST_BLOCK, t->loc);
            push_scope(p);
            parse_statement_list(p, &n->list);
            pop_scope(p);
            break;
        case TOK_SEMICOLON:
            next(p);
            n = new_node(p, AST_EMPTY, t->loc);
            break;
        case TOK_KW_IF:
            next(p);
            n = new_node(p, AST_IF, t->loc);
            if (expect(p, TOK_LPAREN)) {
                n->a = parse_expr(p);
                if (expect(p, TOK_RPAREN)) {
                    n->b = parse_scoped_statement(p);
                    if (!p->panic && accept(p, TOK_KW_ELSE)) {
                        n->c = parse_scoped_statement(p);
                    }
                }
            }
            break;
        case TOK_KW_SWITCH:
            next(p);
            n = new_node(p, AST_SWITCH, t->loc);
            if (expect(p, TOK_LPAREN)) {
                n->a = parse_expr(p);
                if (expect(p, TOK_RPAREN) && expect(p, TOK_LBRACE)) {
                    push_scope(p);
                    parse_statement_list(p, &n->list);
                    pop_scope(p);
                }
            }
            break;
        case TOK_KW_CASE:
            next(p);
            n = new_node(p, AST_CASE, t->loc);
            n->a = parse_expr(p);
            expect(p, TOK_COLON);
            break;
        case TOK_KW_DEFAULT:
            next(p);
            n = new_node(p, AST_DEFAULT, t->loc);
            expect(p, TOK_COLON);
            break;
        case TOK_KW_WHILE:
            next(p);
            n = new_node(p, AST_WHILE, t->loc);
            push_scope(p);
            if (expect(p, TOK_LPAREN)) {
                n->a = parse_condition(p);
                if (expect(p, TOK_RPAREN)) {
                    n->d = parse_statement(p);
                }
            }
            pop_scope(p);
            break;
        case TOK_KW_DO:
            next(p);
            n = new_node(p, AST_DO, t->loc);
            n->d = parse_scoped_statement(p);
            if (!p->panic && expect(p, TOK_KW_WHILE) && expect(p, TOK_LPAREN)) {
                n->a = parse_expr(p);
                if (expect(p, TOK_RPAREN)) {
                    expect(p, TOK_SEMICOLON);
                }
            }
            break;
        case TOK_KW_FOR:
            next(p);
            n = new_node(p, AST_FOR, t->loc);
            push_scope(p);
            if (expect(p, TOK_LPAREN)) {
                // init: declaration or expression statement, includes the ';'
                const token_t* it = peek(p);
                if (accept(p, TOK_SEMICOLON)) {
                    n->a = new_node(p, AST_EMPTY, it->loc);
                } else if (is_decl_start(p)) {
                    n->a = new_node(p, AST_DECL_STMT, it->loc);
                    parse_declaration(p, &n->a->list, false);
                } else {
                    n->a = new_node(p, AST_EXPR_STMT, it->loc);
                    n->a->a = parse_expr(p);
                    expect(p, TOK_SEMICOLON);
                }
                if (!p->panic && !at(p, TOK_SEMICOLON)) {
                    n->b = parse_condition(p);
                }
                if (!p->panic && expect(p, TOK_SEMICOLON)) {
                    if (!at(p, TOK_RPAREN)) {
                        n->c = parse_expr(p);
                    }
                    if (expect(p, TOK_RPAREN)) {
                        n->d = parse_statement(p);
                    }
                }
            }
            pop_scope(p);
            break;
        case TOK_KW_BREAK:
        case TOK_KW_CONTINUE:
        case TOK_KW_DISCARD:
            next(p);
            n = new_node(p, (t->kind == TOK_KW_BREAK) ? AST_BREAK : (t->kind == TOK_KW_CONTINUE) ? AST_CONTINUE : AST_DISCARD, t->loc);
            expect(p, TOK_SEMICOLON);
            break;
        case TOK_KW_RETURN:
            next(p);
            n = new_node(p, AST_RETURN, t->loc);
            if (!at(p, TOK_SEMICOLON)) {
                n->a = parse_expr(p);
            }
            expect(p, TOK_SEMICOLON);
            break;
        default:
            if (is_decl_start(p)) {
                n = new_node(p, AST_DECL_STMT, t->loc);
                parse_declaration(p, &n->list, false);
            } else {
                n = new_node(p, AST_EXPR_STMT, t->loc);
                n->a = parse_expr(p);
                expect(p, TOK_SEMICOLON);
            }
            break;
    }
    leave(p);
    return n;
}

ast_node_t* parse_run(arena_t* a, diag_t* d, const token_arr_t* toks) {
    SKCC_ASSERT((toks->len > 0) && (arr_last(toks).kind == TOK_EOF));
    parser_t p;
    memset(&p, 0, sizeof(p));
    p.a = a;
    p.d = d;
    p.toks = toks->items;
    p.len = toks->len;
    ast_node_t* root = ast_new(a, AST_ROOT, toks->items[0].loc);
    push_scope(&p);
    while (!at(&p, TOK_EOF)) {
        int pos = p.pos;
        if (accept(&p, TOK_SEMICOLON)) {
            continue;
        }
        if (is_decl_start(&p) || (peek(&p)->kind == TOK_KW_VOID)) {
            parse_declaration(&p, &root->list, true);
        } else {
            error_expected(&p, "a declaration");
        }
        if (p.panic) {
            resync(&p);
        }
        if (p.pos == pos) {
            next(&p);
        }
    }
    return root;
}
