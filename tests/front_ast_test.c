// LLM maintained
#include "test.h"

static _skcc_ast_node_t* ident(const char* name) {
    _skcc_src_loc_t loc = { 0, 1, 1 };
    _skcc_ast_node_t* n = _skcc_ast_new(t_arena(), _SKCC_AST_IDENT, loc);
    n->name = _skcc_str_from_cstr(name);
    return n;
}

TEST(ast_dump_expressions) {
    _skcc_src_loc_t loc = { 0, 1, 1 };
    _skcc_ast_node_t* add = _skcc_ast_new(t_arena(), _SKCC_AST_BINARY, loc);
    add->op = _SKCC_TOK_PLUS;
    add->a = ident("a");
    add->b = ident("b");
    _skcc_ast_node_t* call = _skcc_ast_new(t_arena(), _SKCC_AST_CALL, loc);
    call->name = _SKCC_STR("f");
    _skcc_arr_push(t_arena(), &call->list, add);
    _skcc_arr_push(t_arena(), &call->list, ident("c"));
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_ast_dump_expr(call, &sb);
    T_EQ_CSTR(_skcc_sb_str(&sb), "(call f (+ a b) c)");
    _skcc_sb_clear(&sb);
    _skcc_ast_dump_expr(0, &sb);
    T_EQ_CSTR(_skcc_sb_str(&sb), "-");
}

TEST(ast_dump_declarations) {
    _skcc_src_loc_t loc = { 0, 1, 1 };
    _skcc_ast_node_t* v = _skcc_ast_new(t_arena(), _SKCC_AST_VAR_DECL, loc);
    v->quals.flags = _SKCC_QUAL_OUT | _SKCC_QUAL_FLAT;
    _skcc_ast_layout_t l = { _SKCC_STR("location"), 0, loc };
    _skcc_ast_node_t* one = _skcc_ast_new(t_arena(), _SKCC_AST_INT_LIT, loc);
    one->text = _SKCC_STR("1");
    l.value = one;
    _skcc_arr_push(t_arena(), &v->quals.layout, l);
    v->type.name = _SKCC_STR("int");
    v->name = _SKCC_STR("x");
    _skcc_arr_push(t_arena(), &v->array.dims, one);
    _skcc_arr_push(t_arena(), &v->array.dims, (_skcc_ast_node_t*)0);
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_ast_dump(v, &sb);
    T_EQ_CSTR(_skcc_sb_str(&sb), "var layout(location=1) out flat int x[1][]\n");
    T_ASSERT(_skcc_ast_is_array(&v->array));
    T_ASSERT(_skcc_ast_find_layout(&v->quals, "location") != 0);
    T_ASSERT(_skcc_ast_find_layout(&v->quals, "binding") == 0);
}

TEST(ast_names) {
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_ast_kind_name(_SKCC_AST_IFACE_BLOCK)), "iface");
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_ast_kind_name(_SKCC_AST_ROOT)), "root");
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_ast_qual_name(_SKCC_QUAL_WRITEONLY)), "writeonly");
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_ast_qual_name(_SKCC_QUAL_PRECISE)), "precise");
}

void suite_front_ast(void) {
    RUN(ast_dump_expressions);
    RUN(ast_dump_declarations);
    RUN(ast_names);
}
