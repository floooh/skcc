// LLM maintained
#include "test.h"
#include "front/ast.h"
#include "front/lex.h"

static ast_node_t* ident(const char* name) {
    src_loc_t loc = { 0, 1, 1 };
    ast_node_t* n = ast_new(t_arena(), AST_IDENT, loc);
    n->name = str_from_cstr(name);
    return n;
}

TEST(ast_dump_expressions) {
    src_loc_t loc = { 0, 1, 1 };
    ast_node_t* add = ast_new(t_arena(), AST_BINARY, loc);
    add->op = TOK_PLUS;
    add->a = ident("a");
    add->b = ident("b");
    ast_node_t* call = ast_new(t_arena(), AST_CALL, loc);
    call->name = STR("f");
    arr_push(t_arena(), &call->list, add);
    arr_push(t_arena(), &call->list, ident("c"));
    strbuf_t sb;
    sb_init(&sb, t_arena());
    ast_dump_expr(call, &sb);
    T_EQ_CSTR(sb_str(&sb), "(call f (+ a b) c)");
    sb_clear(&sb);
    ast_dump_expr(0, &sb);
    T_EQ_CSTR(sb_str(&sb), "-");
}

TEST(ast_dump_declarations) {
    src_loc_t loc = { 0, 1, 1 };
    ast_node_t* v = ast_new(t_arena(), AST_VAR_DECL, loc);
    v->quals.flags = QUAL_OUT | QUAL_FLAT;
    ast_layout_t l = { STR("location"), 0, loc };
    ast_node_t* one = ast_new(t_arena(), AST_INT_LIT, loc);
    one->text = STR("1");
    l.value = one;
    arr_push(t_arena(), &v->quals.layout, l);
    v->type.name = STR("int");
    v->name = STR("x");
    arr_push(t_arena(), &v->array.dims, one);
    arr_push(t_arena(), &v->array.dims, (ast_node_t*)0);
    strbuf_t sb;
    sb_init(&sb, t_arena());
    ast_dump(v, &sb);
    T_EQ_CSTR(sb_str(&sb), "var layout(location=1) out flat int x[1][]\n");
    T_ASSERT(ast_is_array(&v->array));
    T_ASSERT(ast_find_layout(&v->quals, "location") != 0);
    T_ASSERT(ast_find_layout(&v->quals, "binding") == 0);
}

TEST(ast_names) {
    T_EQ_CSTR(str_from_cstr(ast_kind_name(AST_IFACE_BLOCK)), "iface");
    T_EQ_CSTR(str_from_cstr(ast_kind_name(AST_ROOT)), "root");
    T_EQ_CSTR(str_from_cstr(ast_qual_name(QUAL_WRITEONLY)), "writeonly");
    T_EQ_CSTR(str_from_cstr(ast_qual_name(QUAL_PRECISE)), "precise");
}

void suite_front_ast(void) {
    RUN(ast_dump_expressions);
    RUN(ast_dump_declarations);
    RUN(ast_names);
}
