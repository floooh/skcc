// LLM maintained
#include "front/ast.h"
#include "front/lex.h"
#include "front/types.h"

static const char* kind_names[AST_NUM] = {
    "invalid",
    "int", "uint", "float", "bool", "ident", "unary", "postfix", "binary", "assign", "ternary",
    "comma", "call", "ctor", "index", "field", "method", "init_list", "conv",
    "block", "expr_stmt", "decl_stmt", "if", "for", "while", "do", "switch", "case", "default",
    "break", "continue", "return", "discard", "empty",
    "var", "func", "param", "struct", "iface", "layout_default", "redecl", "precision", "root",
};

static const char* qual_names[QUAL_NUM_BITS] = {
    "const", "in", "out", "inout", "uniform", "buffer", "shared", "flat", "smooth",
    "noperspective", "centroid", "sample", "patch", "readonly", "writeonly", "coherent",
    "volatile", "restrict", "highp", "mediump", "lowp", "invariant", "precise",
};

ast_node_t* ast_new(arena_t* a, ast_kind_t kind, src_loc_t loc) {
    ast_node_t* n = ARENA_NEW(a, ast_node_t);
    n->kind = kind;
    n->loc = loc;
    return n;
}

const char* ast_kind_name(ast_kind_t kind) {
    SKCC_ASSERT((kind >= 0) && (kind < AST_NUM));
    return kind_names[kind];
}

const char* ast_qual_name(uint32_t bit) {
    for (int i = 0; i < QUAL_NUM_BITS; i++) {
        if (bit == (1u << i)) {
            return qual_names[i];
        }
    }
    SKCC_UNREACHABLE();
    return 0;
}

const ast_layout_t* ast_find_layout(const ast_quals_t* q, const char* name) {
    for (int i = 0; i < q->layout.len; i++) {
        if (str_eq_cstr(q->layout.items[i].name, name)) {
            return &q->layout.items[i];
        }
    }
    return 0;
}

bool ast_is_array(const ast_array_t* arr) {
    return arr->dims.len > 0;
}

static void dump_array(const ast_array_t* arr, strbuf_t* sb) {
    for (int i = 0; i < arr->dims.len; i++) {
        sb_putc(sb, '[');
        if (arr->dims.items[i]) {
            ast_dump_expr(arr->dims.items[i], sb);
        }
        sb_putc(sb, ']');
    }
}

static void dump_var(const ast_node_t* n, strbuf_t* sb);

static void dump_type(const ast_type_t* t, strbuf_t* sb) {
    if (t->struct_def) {
        // anonymous struct: members inline
        sb_puts(sb, "struct{");
        for (int i = 0; i < t->struct_def->list.len; i++) {
            if (i > 0) {
                sb_puts(sb, "; ");
            }
            dump_var(t->struct_def->list.items[i], sb);
        }
        sb_putc(sb, '}');
    } else {
        sb_put(sb, t->name);
    }
    dump_array(&t->array, sb);
}

static void dump_quals(const ast_quals_t* q, strbuf_t* sb) {
    if (q->layout.len > 0) {
        sb_puts(sb, "layout(");
        for (int i = 0; i < q->layout.len; i++) {
            const ast_layout_t* l = &q->layout.items[i];
            if (i > 0) {
                sb_putc(sb, ',');
            }
            sb_put(sb, l->name);
            if (l->value) {
                sb_putc(sb, '=');
                ast_dump_expr(l->value, sb);
            }
        }
        sb_puts(sb, ") ");
    }
    for (int i = 0; i < QUAL_NUM_BITS; i++) {
        if (q->flags & (1u << i)) {
            sb_printf(sb, "%s ", qual_names[i]);
        }
    }
}

static void dump_args(const ast_list_t* list, strbuf_t* sb) {
    for (int i = 0; i < list->len; i++) {
        sb_putc(sb, ' ');
        ast_dump_expr(list->items[i], sb);
    }
}

void ast_dump_expr(const ast_node_t* n, strbuf_t* sb) {
    if (!n) {
        sb_puts(sb, "-");
        return;
    }
    switch (n->kind) {
        case AST_INT_LIT:
        case AST_UINT_LIT:
        case AST_FLOAT_LIT:
        case AST_BOOL_LIT:
            sb_put(sb, n->text);
            break;
        case AST_IDENT:
            sb_put(sb, n->name);
            break;
        case AST_UNARY:
        case AST_POSTFIX:
            sb_printf(sb, "(%c%s ", (n->kind == AST_UNARY) ? 'u' : 'p', tok_kind_name((tok_kind_t)n->op));
            ast_dump_expr(n->a, sb);
            sb_putc(sb, ')');
            break;
        case AST_BINARY:
        case AST_ASSIGN:
        case AST_COMMA:
        case AST_INDEX:
            sb_printf(sb, "(%s ", (n->kind == AST_INDEX) ? "[]" : (n->kind == AST_COMMA) ? "," : tok_kind_name((tok_kind_t)n->op));
            ast_dump_expr(n->a, sb);
            sb_putc(sb, ' ');
            ast_dump_expr(n->b, sb);
            sb_putc(sb, ')');
            break;
        case AST_TERNARY:
            sb_puts(sb, "(?: ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, ' ');
            ast_dump_expr(n->b, sb);
            sb_putc(sb, ' ');
            ast_dump_expr(n->c, sb);
            sb_putc(sb, ')');
            break;
        case AST_CALL:
            sb_printf(sb, "(call %.*s", STR_ARG(n->name));
            dump_args(&n->list, sb);
            sb_putc(sb, ')');
            break;
        case AST_CTOR:
            sb_puts(sb, "(ctor ");
            if ((n->type.name.len == 0) && !n->type.struct_def && n->ty) {
                types_put_name(sb, n->ty);  // made by sema from an initializer list
            } else {
                dump_type(&n->type, sb);
            }
            dump_args(&n->list, sb);
            sb_putc(sb, ')');
            break;
        case AST_FIELD:
            sb_puts(sb, "(. ");
            ast_dump_expr(n->a, sb);
            sb_printf(sb, " %.*s)", STR_ARG(n->name));
            break;
        case AST_METHOD:
            sb_printf(sb, "(.%.*s() ", STR_ARG(n->name));
            ast_dump_expr(n->a, sb);
            dump_args(&n->list, sb);
            sb_putc(sb, ')');
            break;
        case AST_VAR_DECL:
            // declaration as a condition
            dump_var(n, sb);
            break;
        case AST_INIT_LIST:
            sb_putc(sb, '{');
            for (int i = 0; i < n->list.len; i++) {
                if (i > 0) {
                    sb_putc(sb, ' ');
                }
                ast_dump_expr(n->list.items[i], sb);
            }
            sb_putc(sb, '}');
            break;
        case AST_CONVERT:
            sb_puts(sb, "(conv ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, ')');
            break;
        default:
            sb_printf(sb, "<%s>", ast_kind_name(n->kind));
            break;
    }
    if (n->ty && (n->kind != AST_VAR_DECL)) {
        sb_putc(sb, ':');
        types_put_name(sb, n->ty);
    }
}

static void indent(strbuf_t* sb, int level) {
    for (int i = 0; i < level; i++) {
        sb_puts(sb, "  ");
    }
}

static void dump_var(const ast_node_t* n, strbuf_t* sb) {
    sb_puts(sb, "var ");
    dump_quals(&n->quals, sb);
    dump_type(&n->type, sb);
    sb_printf(sb, " %.*s", STR_ARG(n->name));
    dump_array(&n->array, sb);
    if (n->a) {
        sb_puts(sb, " = ");
        ast_dump_expr(n->a, sb);
    }
}

// statements that also appear inline in a for header
static void dump_inline_stmt(const ast_node_t* n, strbuf_t* sb) {
    if (!n || (n->kind == AST_EMPTY)) {
        return;
    }
    if (n->kind == AST_EXPR_STMT) {
        ast_dump_expr(n->a, sb);
    } else if (n->kind == AST_DECL_STMT) {
        for (int i = 0; i < n->list.len; i++) {
            if (i > 0) {
                sb_puts(sb, ", ");
            }
            dump_var(n->list.items[i], sb);
        }
    } else {
        sb_printf(sb, "<%s>", ast_kind_name(n->kind));
    }
}

static void dump_node(const ast_node_t* n, strbuf_t* sb, int level);

static void dump_list(const ast_list_t* list, strbuf_t* sb, int level) {
    for (int i = 0; i < list->len; i++) {
        dump_node(list->items[i], sb, level);
    }
}

static void dump_node(const ast_node_t* n, strbuf_t* sb, int level) {
    if (!n) {
        return;
    }
    if (n->kind == AST_DECL_STMT) {
        for (int i = 0; i < n->list.len; i++) {
            dump_node(n->list.items[i], sb, level);
        }
        return;
    }
    indent(sb, level);
    switch (n->kind) {
        case AST_ROOT:
            sb_puts(sb, "root\n");
            dump_list(&n->list, sb, level + 1);
            break;
        case AST_FUNC:
            sb_puts(sb, n->b ? "func " : "proto ");
            dump_quals(&n->quals, sb);
            dump_type(&n->type, sb);
            sb_printf(sb, " %.*s (", STR_ARG(n->name));
            for (int i = 0; i < n->list.len; i++) {
                const ast_node_t* p = n->list.items[i];
                sb_puts(sb, (i > 0) ? ", " : "");
                dump_quals(&p->quals, sb);
                dump_type(&p->type, sb);
                if (p->name.len > 0) {
                    sb_printf(sb, " %.*s", STR_ARG(p->name));
                }
                dump_array(&p->array, sb);
            }
            sb_puts(sb, ")\n");
            if (n->b) {
                dump_list(&n->b->list, sb, level + 1);
            }
            break;
        case AST_VAR_DECL:
            dump_var(n, sb);
            sb_putc(sb, '\n');
            break;
        case AST_STRUCT:
            sb_printf(sb, "struct %.*s\n", STR_ARG(n->name));
            dump_list(&n->list, sb, level + 1);
            break;
        case AST_IFACE_BLOCK:
            sb_puts(sb, "iface ");
            dump_quals(&n->quals, sb);
            sb_put(sb, n->name);
            if (n->inst.len > 0) {
                sb_printf(sb, " %.*s", STR_ARG(n->inst));
                dump_array(&n->inst_array, sb);
            }
            sb_putc(sb, '\n');
            dump_list(&n->list, sb, level + 1);
            break;
        case AST_LAYOUT_DEFAULT:
            sb_puts(sb, "layout_default ");
            dump_quals(&n->quals, sb);
            sb_putc(sb, '\n');
            break;
        case AST_REDECL:
            sb_puts(sb, "redecl ");
            dump_quals(&n->quals, sb);
            sb_put(sb, n->name);
            sb_putc(sb, '\n');
            break;
        case AST_PRECISION:
            sb_puts(sb, "precision ");
            dump_quals(&n->quals, sb);
            dump_type(&n->type, sb);
            sb_putc(sb, '\n');
            break;
        case AST_BLOCK:
            sb_puts(sb, "{\n");
            dump_list(&n->list, sb, level + 1);
            break;
        case AST_EXPR_STMT:
            ast_dump_expr(n->a, sb);
            sb_putc(sb, '\n');
            break;
        case AST_IF:
            sb_puts(sb, "if ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, '\n');
            dump_node(n->b, sb, level + 1);
            if (n->c) {
                indent(sb, level);
                sb_puts(sb, "else\n");
                dump_node(n->c, sb, level + 1);
            }
            break;
        case AST_FOR:
            sb_puts(sb, "for (");
            dump_inline_stmt(n->a, sb);
            sb_puts(sb, "; ");
            if (n->b) {
                ast_dump_expr(n->b, sb);
            }
            sb_puts(sb, "; ");
            if (n->c) {
                ast_dump_expr(n->c, sb);
            }
            sb_puts(sb, ")\n");
            dump_node(n->d, sb, level + 1);
            break;
        case AST_WHILE:
            sb_puts(sb, "while ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, '\n');
            dump_node(n->d, sb, level + 1);
            break;
        case AST_DO:
            sb_puts(sb, "do\n");
            dump_node(n->d, sb, level + 1);
            indent(sb, level);
            sb_puts(sb, "while ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, '\n');
            break;
        case AST_SWITCH:
            sb_puts(sb, "switch ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, '\n');
            dump_list(&n->list, sb, level + 1);
            break;
        case AST_CASE:
            sb_puts(sb, "case ");
            ast_dump_expr(n->a, sb);
            sb_putc(sb, '\n');
            break;
        case AST_RETURN:
            sb_puts(sb, "return");
            if (n->a) {
                sb_putc(sb, ' ');
                ast_dump_expr(n->a, sb);
            }
            sb_putc(sb, '\n');
            break;
        case AST_DEFAULT:
        case AST_BREAK:
        case AST_CONTINUE:
        case AST_DISCARD:
            sb_printf(sb, "%s\n", ast_kind_name(n->kind));
            break;
        case AST_EMPTY:
            sb_puts(sb, ";\n");
            break;
        default:
            ast_dump_expr(n, sb);
            sb_putc(sb, '\n');
            break;
    }
}

void ast_dump(const ast_node_t* node, strbuf_t* sb) {
    dump_node(node, sb, 0);
}
