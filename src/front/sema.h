// LLM maintained
// sema: semantic analysis of one shader stage. Resolves names and types,
// selects overloads, checks the GLSL 4.50 rules and annotates the AST
// (see the 'filled by front/sema' fields in front/ast.h). Inserts
// AST_CONVERT nodes for implicit conversions and replaces initializer
// lists with constructors. See .claude/spec/03-glsl-language.md.
#pragma once
#include "front/ast.h"
#include "front/builtins.h"

typedef enum {
    SYM_VAR,
    SYM_FUNC,
    SYM_TYPE,               // struct name
} sym_kind_t;

typedef enum {
    STORAGE_NONE,           // functions, types
    STORAGE_LOCAL,
    STORAGE_PARAM,
    STORAGE_GLOBAL,         // global variable without storage qualifier
    STORAGE_CONST,          // const variable (global or local)
    STORAGE_SPEC_CONST,     // layout(constant_id=N) const
    STORAGE_IN,
    STORAGE_OUT,
    STORAGE_UNIFORM,        // opaque uniforms and uniform blocks
    STORAGE_PUSH_CONSTANT,  // layout(push_constant) uniform block
    STORAGE_BUFFER,
    STORAGE_SHARED,
} storage_t;

typedef struct sym_t sym_t;
typedef ARR(sym_t*) sym_list_t;

struct sym_t {
    sym_kind_t kind;
    str_t name;
    src_loc_t loc;
    const type_t* type;         // variables and types; return type of functions
    storage_t storage;
    uint32_t quals;             // QUAL_* bits (block members: with the block's bits)
    ast_node_t* decl;           // AST_VAR_DECL, AST_PARAM, AST_IFACE_BLOCK, AST_STRUCT, AST_FUNC
    const const_val_t* cval;    // const variables: folded value
    uint8_t constness;          // AST_CONST_*: const variables and built-in constants
    bool builtin;               // built-in variable
    bool used;
    int id;                     // creation order
    // variables
    int location;               // layout(location), -1 when not set
    int binding;                // layout(binding), -1 when not set
    int set;                    // layout(set), -1 when not set
    int max_index;              // highest constant index of an implicitly sized array, -1
    // members of a block without instance name
    sym_t* block;               // the block variable
    int member;
    // functions
    ast_node_t* def;            // AST_FUNC with the body
    int num_params;
    const type_t** params;
    uint32_t* param_quals;      // QUAL_IN, QUAL_OUT, QUAL_INOUT, QUAL_CONST, memory qualifiers
    sym_list_t calls;           // user functions called by this function
    src_loc_t call_loc;         // first call
};

typedef enum {
    DEPTH_LAYOUT_NONE,
    DEPTH_LAYOUT_ANY,
    DEPTH_LAYOUT_GREATER,
    DEPTH_LAYOUT_LESS,
    DEPTH_LAYOUT_UNCHANGED,
} depth_layout_t;

typedef struct {
    stage_t stage;
    types_t types;
    builtins_t builtins;
    ast_node_t* root;
    sym_list_t globals;         // global variables, blocks and used built-ins, in order
    sym_list_t funcs;           // user functions in declaration order
    sym_t* main;
    // execution modes
    int local_size[3];          // compute: work group size (default 1)
    int local_size_id[3];       // compute: spec constant ids, -1 when not set
    bool early_fragment_tests;
    depth_layout_t depth_layout;
} sema_t;

// returns false when there are errors (see the diag)
bool sema_run(sema_t* s, arena_t* a, diag_t* d, ast_node_t* root, stage_t stage);
const char* sema_storage_name(storage_t st);
// text dump for tests and --x-stop-after sema: globals, then the typed AST
void sema_dump(const sema_t* s, strbuf_t* sb);
