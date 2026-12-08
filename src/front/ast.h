// LLM maintained
// ast: syntax tree nodes made by front/parse, and a text dump for tests.
// One node struct for all kinds; the comment of each kind lists the fields it uses.
// front/sema fills the fields after 'filled by front/sema'.
#pragma once
#include "base/diag.h"
#include "base/arr.h"

typedef struct ast_node_t ast_node_t;
struct type_t;
struct sym_t;
struct const_val_t;
struct builtin_sig_t;
typedef ARR(ast_node_t*) ast_list_t;

typedef enum {
    AST_INVALID,
    // expressions
    AST_INT_LIT,        // text
    AST_UINT_LIT,       // text
    AST_FLOAT_LIT,      // text
    AST_BOOL_LIT,       // text ("true" or "false")
    AST_IDENT,          // name
    AST_UNARY,          // op (TOK_PLUS, TOK_MINUS, TOK_NOT, TOK_TILDE, TOK_INC, TOK_DEC), a
    AST_POSTFIX,        // op (TOK_INC, TOK_DEC), a
    AST_BINARY,         // op, a, b
    AST_ASSIGN,         // op (TOK_ASSIGN, TOK_PLUS_ASSIGN, ...), a, b
    AST_TERNARY,        // a ? b : c
    AST_COMMA,          // a, b
    AST_CALL,           // name, list (args)
    AST_CTOR,           // type, list (args)
    AST_INDEX,          // a[b]
    AST_FIELD,          // a.name (member or swizzle)
    AST_METHOD,         // a.name(list), only length()
    AST_INIT_LIST,      // { list }, sema replaces it with AST_CTOR
    AST_CONVERT,        // implicit conversion of a to ty, made by sema
    // statements
    AST_BLOCK,          // { list }
    AST_EXPR_STMT,      // a
    AST_DECL_STMT,      // list (AST_VAR_DECL)
    AST_IF,             // if (a) b else c
    AST_FOR,            // for (a; b; c) d, a is a statement, b (expression or AST_VAR_DECL) and c can be NULL
    AST_WHILE,          // while (a) d, a is an expression or AST_VAR_DECL
    AST_DO,             // do d while (a)
    AST_SWITCH,         // switch (a) { list }
    AST_CASE,           // case a:
    AST_DEFAULT,        // default:
    AST_BREAK,
    AST_CONTINUE,
    AST_RETURN,         // a can be NULL
    AST_DISCARD,
    AST_EMPTY,          // ;
    // declarations
    AST_VAR_DECL,       // quals, type, name, array, a (initializer, can be NULL)
    AST_FUNC,           // type (return), name, list (AST_PARAM), b (body, NULL for a prototype)
    AST_PARAM,          // quals, type, name (can be empty), array
    AST_STRUCT,         // name, list (AST_VAR_DECL members)
    AST_IFACE_BLOCK,    // quals, name (block name), list (members), inst (instance name), inst_array
    AST_LAYOUT_DEFAULT, // quals only, e.g. layout(local_size_x=64) in;
    AST_REDECL,         // quals, name: qualifier-only redeclaration, e.g. invariant gl_Position;
    AST_PRECISION,      // quals (precision), type
    AST_ROOT,           // list (global declarations)
    AST_NUM,
} ast_kind_t;

// qualifier bits
enum {
    QUAL_CONST = (1 << 0),
    QUAL_IN = (1 << 1),
    QUAL_OUT = (1 << 2),
    QUAL_INOUT = (1 << 3),
    QUAL_UNIFORM = (1 << 4),
    QUAL_BUFFER = (1 << 5),
    QUAL_SHARED = (1 << 6),
    QUAL_FLAT = (1 << 7),
    QUAL_SMOOTH = (1 << 8),
    QUAL_NOPERSPECTIVE = (1 << 9),
    QUAL_CENTROID = (1 << 10),
    QUAL_SAMPLE = (1 << 11),
    QUAL_PATCH = (1 << 12),
    QUAL_READONLY = (1 << 13),
    QUAL_WRITEONLY = (1 << 14),
    QUAL_COHERENT = (1 << 15),
    QUAL_VOLATILE = (1 << 16),
    QUAL_RESTRICT = (1 << 17),
    QUAL_HIGHP = (1 << 18),
    QUAL_MEDIUMP = (1 << 19),
    QUAL_LOWP = (1 << 20),
    QUAL_INVARIANT = (1 << 21),
    QUAL_PRECISE = (1 << 22),
    QUAL_NUM_BITS = 23,
};

// one layout() entry: name or name=value
typedef struct {
    str_t name;
    ast_node_t* value;      // NULL when there is no value
    src_loc_t loc;
} ast_layout_t;

typedef ARR(ast_layout_t) ast_layout_list_t;

typedef struct {
    uint32_t flags;         // QUAL_*
    ast_layout_list_t layout;
} ast_quals_t;

// array part of a type or declarator, one entry per dimension (outer first),
// NULL entries are unsized dimensions: a[2][] has dims { 2, NULL }
typedef struct {
    ast_list_t dims;
} ast_array_t;

typedef struct {
    str_t name;             // builtin type name or struct name, empty for an anonymous struct
    ast_node_t* struct_def; // AST_STRUCT of an anonymous embedded struct specifier, else NULL
    ast_array_t array;      // type-level array, e.g. float[4]
    src_loc_t loc;
} ast_type_t;

struct ast_node_t {
    ast_kind_t kind;
    src_loc_t loc;
    int op;                 // tok_kind_t for operators
    str_t name;
    str_t text;             // literal text
    ast_quals_t quals;
    ast_type_t type;
    ast_array_t array;      // declarator array
    str_t inst;             // interface block instance name
    ast_array_t inst_array;
    ast_node_t* a;
    ast_node_t* b;
    ast_node_t* c;
    ast_node_t* d;
    ast_list_t list;
    // filled by front/sema
    const struct type_t* ty;            // expression type; declared type of declarations
    struct sym_t* sym;                  // AST_IDENT, AST_CALL (user function), declarations
    const struct const_val_t* cval;     // folded value of a constant expression (spec constants: with the default values)
    const struct builtin_sig_t* bsig;   // AST_CALL of a built-in function
    uint8_t constness;                  // AST_CONST_*
    int member;                         // AST_FIELD: struct member index, -1 for a swizzle
    uint8_t swizzle_len;                // AST_FIELD: swizzle length
    uint8_t swizzle[4];                 // AST_FIELD: swizzle component indices
};

// constness of an expression
enum {
    AST_CONST_NONE,
    AST_CONST_SPEC,     // specialization constant expression
    AST_CONST_FULL,     // constant expression
};

ast_node_t* ast_new(arena_t* a, ast_kind_t kind, src_loc_t loc);
const char* ast_kind_name(ast_kind_t kind);
// qualifier keyword for one QUAL_* bit
const char* ast_qual_name(uint32_t bit);
// find a layout entry by name, or NULL
const ast_layout_t* ast_find_layout(const ast_quals_t* q, const char* name);
bool ast_is_array(const ast_array_t* arr);
// S-expression style dump, one declaration or statement per line
void ast_dump(const ast_node_t* node, strbuf_t* sb);
// dump of one expression on a single line
void ast_dump_expr(const ast_node_t* expr, strbuf_t* sb);
