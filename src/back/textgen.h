// LLM maintained
// textgen: shared parts of the text backends: names, use counts, expression
// forwarding, temporaries and the structured control flow walker.
// See doc/spec/07-backends.md (Shared rules).
#pragma once
#include "spirv/spv.h"
#include "spirv/reflect.h"
#include "base/diag.h"

// operator precedence (C-like), higher binds tighter
enum {
    TG_PREC_LOWEST,
    TG_PREC_ASSIGN,
    TG_PREC_TERNARY,
    TG_PREC_LOR,
    TG_PREC_LXOR,
    TG_PREC_LAND,
    TG_PREC_BOR,
    TG_PREC_BXOR,
    TG_PREC_BAND,
    TG_PREC_EQ,
    TG_PREC_REL,
    TG_PREC_SHIFT,
    TG_PREC_ADD,
    TG_PREC_MUL,
    TG_PREC_UNARY,
    TG_PREC_POSTFIX,
    TG_PREC_PRIMARY,
};

typedef struct {
    str_t s;
    int prec;
} tg_expr_t;

// how an instruction with a result is written
typedef enum {
    TG_PURE,        // expression, written at its use when used once in its block
    TG_LOAD,        // like TG_PURE, but no memory write may come before the use
    TG_SIDE,        // side effects: always an own statement
    TG_INLINE,      // pointers and opaque values: written at each use
    TG_CUSTOM,      // the backend writes the statement (hooks.stmt), result is a temporary
} tg_kind_t;

typedef struct tg_t tg_t;

typedef struct {
    // expression of an instruction with a result (not a constant)
    tg_expr_t (*expr)(tg_t* g, const spv_inst_t* inst);
    // expression of a constant (also OpUndef and spec constants)
    tg_expr_t (*constant)(tg_t* g, const spv_inst_t* inst);
    // statement of an instruction without a result, or of a TG_CUSTOM instruction
    void (*stmt)(tg_t* g, const spv_inst_t* inst);
    // declaration "<type> <name>" (with array suffixes)
    str_t (*decl)(tg_t* g, uint32_t type, str_t name);
    // optional: kind of an instruction, -1 for the default
    int (*kind)(tg_t* g, const spv_inst_t* inst);
    // optional: statements before each return of the entry point
    void (*before_return)(tg_t* g);
    // optional: true when a name is reserved in the target language
    bool (*reserved)(str_t name);
    // optional: index expression in an access path, default tg_value
    str_t (*index)(tg_t* g, uint32_t id);
    // optional: statements at the start of the entry point (after the locals)
    void (*prologue)(tg_t* g);
    // type name for constructors and conversions ("vec3", "float3x4")
    str_t (*type_name)(tg_t* g, uint32_t type);
    // optional: true when a struct member is a packed vector (components as "[k]")
    bool (*packed)(tg_t* g, uint32_t sid, int idx);
} tg_hooks_t;

typedef struct {
    bool is_loop;
    uint32_t merge;
    uint32_t cont;
    uint32_t header;
} tg_scope_t;

#define TG_MAX_SCOPES (64)

struct tg_t {
    arena_t* a;
    diag_t* d;
    src_loc_t loc;
    bool ok;
    const spv_module_t* m;
    tg_hooks_t hooks;
    void* user;
    strbuf_t* out;
    int indent;
    uint32_t bound;
    // per id
    str_t* names;
    uint16_t* flags;
    int* uses;
    uint32_t* def_block;
    int* def_idx;
    uint32_t* user_block;
    int* user_idx;
    ARR(str_t) used_names;
    // current function
    const spv_func_t* func;
    bool is_entry;
    const spv_block_t** blocks;     // by label id
    int* block_pos;                 // by label id, order in the function
    tg_scope_t scopes[TG_MAX_SCOPES];
    int num_scopes;
    bool no_break;                  // in a copied continue block inside a switch
    // module info (tg_module_info)
    uint32_t entry;                 // entry point function id
    const uint32_t* iface;          // entry point interface ids
    int num_iface;
    bool* used;                     // by id: used by an instruction in a function
    // target options (set by the backend after tg_init)
    const char* target;             // target name for messages
    str_t entry_ret;                // "return <entry_ret>;" in the entry point, "": "return;"
    const char* discard;            // statement for OpKill, default "discard;"
    bool switch_no_fallthrough;     // each case gets a 'default', cases do not fall through (WGSL)
    bool array_copy;                // arrays are not assignable: copy them one element at a time (MSL)
    bool keep_member_names;         // member names are never renamed (GLSL: sokol_gfx GL finds uniforms by name)
    // features with an error or runtime-feature warning already (tg_need, tg_runtime_feature)
    const char* reported[16];
    int num_reported;
    bool lenient;               // a runtime feature is missing, version checks only warn
};

void tg_init(tg_t* g, arena_t* a, diag_t* d, src_loc_t loc, const spv_module_t* m, strbuf_t* out, const tg_hooks_t* hooks, void* user);
void tg_error(tg_t* g, const char* fmt, ...);

// --- module lookups ---
const spv_inst_t* tg_def(const tg_t* g, uint32_t id);
str_t tg_opname(const tg_t* g, uint32_t id);                       // OpName or ""
str_t tg_member_name(const tg_t* g, uint32_t sid, int idx);        // OpMemberName or "_m<idx>"
bool tg_deco(const tg_t* g, uint32_t id, spv_decoration_t d, uint32_t* val);
bool tg_member_deco(const tg_t* g, uint32_t sid, int idx, spv_decoration_t d, uint32_t* val);
const spv_inst_t* tg_type(const tg_t* g, uint32_t id);             // type of a value id
const spv_inst_t* tg_pointee(const tg_t* g, uint32_t ptr_type);   // pointee of a pointer type id
const spv_inst_t* tg_scalar_type(const tg_t* g, uint32_t type);   // scalar of a vector/matrix type
int tg_vec_size(const tg_t* g, uint32_t type);                     // 1 for scalars
bool tg_is_opaque(const tg_t* g, uint32_t type);
bool tg_is_signed(const tg_t* g, uint32_t type);                   // signed int scalar or vector
bool tg_is_float(const tg_t* g, uint32_t type);
bool tg_is_const_op(uint16_t op);
bool tg_const_u32(const tg_t* g, uint32_t id, uint32_t* out);       // value of a 32-bit OpConstant
str_t tg_string(const spv_inst_t* inst, int op_idx);               // string literal operand
// entry point, interface ids and used globals; false without an entry point
bool tg_module_info(tg_t* g);
bool tg_in_iface(const tg_t* g, uint32_t id);
// variable at the root of a pointer, image or sampled image value, 0: none
uint32_t tg_root_var(const tg_t* g, uint32_t id);
// strip array types
const spv_inst_t* tg_strip_arrays(const tg_t* g, uint32_t type);
// built-in of a variable, -1: none
int tg_builtin(const tg_t* g, uint32_t var);

// image operands of an image instruction, starting at operand 'first'
typedef struct {
    uint32_t bias, lod, dx, dy, offset, sample;
    bool const_offset;
} tg_img_ops_t;
tg_img_ops_t tg_image_ops(tg_t* g, const spv_inst_t* i, int first);

// --- names ---
// a name that never changes (interface and resource names)
void tg_fix_name(tg_t* g, uint32_t id, str_t name);
// a unique name, based on the wish (reserved words get a '_' suffix)
str_t tg_unique(tg_t* g, str_t wish, uint32_t id);
// give all ids with an OpName a unique name (call after tg_fix_name)
void tg_assign_names(tg_t* g);
// name of an id, "_<id>" when it has none
str_t tg_name(tg_t* g, uint32_t id);

// --- expressions ---
tg_expr_t tg_value(tg_t* g, uint32_t id);
// expression text, in parentheses when its precedence is below min_prec
str_t tg_operand(tg_t* g, uint32_t id, int min_prec);
str_t tg_paren(tg_t* g, tg_expr_t e, int min_prec);
tg_expr_t tg_mk(str_t s, int prec);
tg_expr_t tg_fmt(tg_t* g, int prec, const char* fmt, ...);
// shortest float literal that reads back the same, always with '.' or 'e'
str_t tg_float_literal(tg_t* g, float f);
// first statement of a TG_CUSTOM result: "<decl> = <init>;" ("<name> = <init>;"
// when hoisted, no '=' part when init is empty), returns the name
str_t tg_custom_decl(tg_t* g, const spv_inst_t* inst, str_t init);
// "<lhs> = <rhs>;", for arrays with array_copy a copy loop
void tg_assign(tg_t* g, str_t lhs, uint32_t type, str_t rhs);
// "<decl> = <init>;", for arrays with array_copy a declaration and a copy loop
void tg_decl_init(tg_t* g, uint32_t type, str_t name, str_t init);
// operand that is written more than once: a forwarded value gets a temporary first
str_t tg_shared(tg_t* g, uint32_t id, int min_prec);
// "fn(a, b, ...)" of value ids
tg_expr_t tg_call(tg_t* g, const char* fn, const uint32_t* ids, int n);
tg_expr_t tg_call1(tg_t* g, const char* fn, uint32_t a);
tg_expr_t tg_call2(tg_t* g, const char* fn, uint32_t a, uint32_t b);
tg_expr_t tg_call3(tg_t* g, const char* fn, uint32_t a, uint32_t b, uint32_t c);
// "a <op> b" of the first two operands
tg_expr_t tg_binop(tg_t* g, const spv_inst_t* i, const char* op, int prec);
// base followed by indices (".member", ".x", "[i]"); type: type id of the base,
// updated to the result type; literal: indices are literals, not ids
str_t tg_access(tg_t* g, str_t base, uint32_t* type, const uint32_t* idx, int n, bool literal);
const char* tg_comp_name(uint32_t k);
// vector shuffle: a swizzle, or a constructor of components
tg_expr_t tg_shuffle(tg_t* g, const spv_inst_t* i);
// expressions with the same text in the C-like targets (operators, access paths,
// constructors, conversions); false when the instruction is not one of them
bool tg_common_expr(tg_t* g, const spv_inst_t* i, tg_expr_t* out);

// --- shared backend helpers ---
// target languages of the GLSL.std.450 table
typedef enum { TG_LANG_GLSL, TG_LANG_HLSL, TG_LANG_MSL, TG_LANG_WGSL, TG_LANG_NUM } tg_lang_t;
// a GLSL.std.450 function: GLSL versions (core, es; 0: not in ES) and the
// direct function name per target (NULL: the backend writes another form)
typedef struct {
    uint16_t op;
    int core, es;
    const char* name[TG_LANG_NUM];
} tg_ext_func_t;
// table row of a GLSL.std.450 op, NULL when unknown
const tg_ext_func_t* tg_ext_func(uint32_t op);
// direct call of a GLSL.std.450 instruction in a target; false when it has no direct name
bool tg_ext_call(tg_t* g, const spv_inst_t* i, tg_lang_t lang, tg_expr_t* out);
// literal forms of a target
typedef struct {
    const char* float_suffix;   // "f" (WGSL) or ""
    const char* int_suffix;     // "i" (WGSL) or ""
    const char* int_min;        // INT32_MIN as an expression
    const char* float_bits;     // NaN and Inf: "<float_bits>(0x...u)", NULL: tg_float_literal
    bool doubles;               // 64-bit floats as "LF" literals (GLSL), else an error
} tg_lits_t;
// literal of a scalar constant (type t, value words v)
tg_expr_t tg_scalar_const(tg_t* g, const spv_inst_t* t, const uint32_t* v, const tg_lits_t* l);
// true, false, scalar constants and composite constructors (hooks.type_name);
// false for other constants (null, undef)
bool tg_constant(tg_t* g, const spv_inst_t* i, const tg_lits_t* l, tg_expr_t* out);
// a stage input or output variable
typedef struct {
    const spv_inst_t* var;
    uint32_t type;          // pointee type
    uint32_t loc;           // Location, 0 for built-ins
    int builtin;            // -1: none
    str_t member;           // struct member name (built-ins: "gl_Position", "gl_FragCoord" or the OpName)
} tg_io_t;
typedef ARR(tg_io_t) tg_ios_t;
// interface variables of one direction in struct order: by location, then the
// built-ins. Location variables get the fixed name "<prefix>.<member>";
// interface blocks give an error and are skipped.
tg_ios_t tg_io_vars(tg_t* g, bool in, const char* prefix);
// "struct <name>\n{\n<body>};\n\n" when the body is not empty
void tg_struct_block(tg_t* g, const char* name, str_t body);
// fmt with '$' replaced by a and '@' by t
str_t tg_subst(tg_t* g, const char* fmt, str_t a, str_t t);
// "<function> is not supported" error for a GLSL.std.450 instruction, returns "0"
tg_expr_t tg_ext_unsupported(tg_t* g, uint32_t op);
// error "<feature> is not supported by <target>" once per feature when ok is false; returns ok
bool tg_need(tg_t* g, const char* feature, bool ok);
// like tg_need, but a warning for features that sokol_gfx checks at runtime
// (compute, storage buffers and images, MSAA textures, dual-source blending):
// the code is written anyway, as sokol-shdc does; sets g->lenient when not ok
void tg_runtime_feature(tg_t* g, const char* feature, bool ok);
// name of an atomic read-modify-write op, NULL for other ops; names in the order
// exchange, compare-exchange, add, min, max, and, or, xor
const char* tg_atomic_name(uint16_t op, const char* const names[8]);
// scalar type name of a type; names: bool, int, uint, float (64-bit types: error)
const char* tg_scalar_name(tg_t* g, uint32_t type, const char* const names[4]);
// image type of an image or sampled image value
const spv_inst_t* tg_image_type(tg_t* g, uint32_t id);
// array or struct type
bool tg_is_aggregate(tg_t* g, uint32_t type);
// texture and sampler expressions of a (sampled) image value
void tg_tex_smp(tg_t* g, uint32_t id, str_t* tex, str_t* smp);
// outerProduct as a constructor of columns "a * b.x, a * b.y, ..." (hooks.type_name)
tg_expr_t tg_outer_product(tg_t* g, const spv_inst_t* i);
// '>>' with the signedness of the op: a cast when the operand has the other one;
// names: int, uint, int vector prefix, uint vector prefix ("ivec" or "int")
tg_expr_t tg_shift_right(tg_t* g, const spv_inst_t* i, bool arith, const char* const names[4]);
// vertex position options at the end of a vertex shader: fixup (z from [-1, 1]
// to [0, 1], to_gl: the other way) and flip (y = -y)
void tg_pos_fixup(tg_t* g, const char* pos, bool fixup, bool to_gl, bool flip);
// fixed names: the words in fixed, then the resource names of the reflection
void tg_fix_resource_names(tg_t* g, const refl_bindings_t* b, const char* const* fixed, int num_fixed);

// --- output ---
void tg_line(tg_t* g, const char* fmt, ...);
// body of a function: '{', local variables, statements, '}'; the caller
// writes the signature line before
void tg_function_body(tg_t* g, const spv_func_t* f, bool entry);
