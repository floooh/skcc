// LLM maintained
// types: the GLSL type system. Types are unique: two equal types have the
// same pointer (a struct type is equal only to itself). Memory layout
// (std140, std430) and constant values.
// See .claude/spec/03-glsl-language.md (Types).
#pragma once
#include "base/diag.h"

typedef enum {
    TYPE_VOID,
    TYPE_BOOL,
    TYPE_INT,
    TYPE_UINT,
    TYPE_FLOAT,
    TYPE_DOUBLE,
    TYPE_VECTOR,        // elem: scalar, count: 2..4
    TYPE_MATRIX,        // elem: column vector (float or double), count: columns
    TYPE_ARRAY,         // elem, count (0: unsized)
    TYPE_STRUCT,        // name, members
    TYPE_SAMPLER,       // sampler, samplerShadow (shadow)
    TYPE_TEXTURE,       // textureXX: elem (sampled scalar), dim, arrayed, ms
    TYPE_SAMPLED,       // combined image sampler samplerXX: elem, dim, arrayed, ms, shadow
    TYPE_IMAGE,         // imageXX: elem, dim, arrayed, ms
    TYPE_SUBPASS,       // subpassInput, subpassInputMS: elem, ms
    TYPE_NUM,
} type_kind_t;

typedef enum {
    DIM_1D,
    DIM_2D,
    DIM_3D,
    DIM_CUBE,
    DIM_RECT,
    DIM_BUFFER,
    DIM_SUBPASS,
} type_dim_t;

typedef struct type_t type_t;
struct ast_node_t;

// memory layout rules for uniform and buffer blocks
typedef enum {
    LAYOUT_STD140,
    LAYOUT_STD430,
} layout_rule_t;

typedef struct {
    str_t name;
    const type_t* type;
    struct ast_node_t* decl;    // AST_VAR_DECL of the member (qualifiers, layout)
    src_loc_t loc;
    // members of uniform and buffer blocks (set by front/sema)
    int offset;                 // byte offset
    bool row_major;             // matrix layout of the member
} type_member_t;

struct type_t {
    type_kind_t kind;
    int count;
    const type_t* elem;
    type_dim_t dim;
    bool arrayed;
    bool ms;
    bool shadow;
    // structs and interface blocks
    str_t name;
    type_member_t* members;
    int num_members;
    bool is_block;
    layout_rule_t rule;         // uniform and buffer blocks
    int id;                     // creation order
};

typedef struct {
    arena_t* arena;
    const type_t* scalars[TYPE_DOUBLE + 1];
    const type_t* vectors[TYPE_DOUBLE + 1][5];
    const type_t* matrices[2][5][5];    // [double][columns][rows]
    ARR(const type_t*) others;          // arrays, opaque types, structs
    int next_id;
} types_t;

void types_init(types_t* ts, arena_t* a);
const type_t* types_scalar(types_t* ts, type_kind_t kind);
// n == 1 gives the scalar
const type_t* types_vector(types_t* ts, type_kind_t scalar, int n);
// scalar: TYPE_FLOAT or TYPE_DOUBLE
const type_t* types_matrix(types_t* ts, type_kind_t scalar, int cols, int rows);
// count 0: unsized
const type_t* types_array(types_t* ts, const type_t* elem, int count);
// sampled: TYPE_FLOAT, TYPE_INT or TYPE_UINT (TYPE_VOID for TYPE_SAMPLER)
const type_t* types_opaque(types_t* ts, type_kind_t kind, type_kind_t sampled, type_dim_t dim, bool arrayed, bool ms, bool shadow);
// a new struct type, the caller fills the members
type_t* types_new_struct(types_t* ts, str_t name, int num_members);
// built-in type by name, NULL when name is no built-in type name
// (int64 type names and atomic_uint give NULL)
const type_t* types_from_name(types_t* ts, str_t name);
// GLSL spelling of a type, e.g. "vec4", "float[3]", "S", "sampler2D"
str_t types_name(arena_t* a, const type_t* t);
void types_put_name(strbuf_t* sb, const type_t* t);

// builtin type name of Vulkan GLSL 4.50 (scalars, vectors, matrices,
// samplers, textures, images, subpass inputs) or an extension type name
// that the parser must know (int64_t, ...). Not: atomic_uint.
bool types_is_builtin_name(str_t name);
// int64 or uint64 type names (GL_ARB_gpu_shader_int64)
bool types_is_int64_name(str_t name);

// queries
bool types_is_scalar(const type_t* t);
bool types_is_vector(const type_t* t);
bool types_is_matrix(const type_t* t);
// scalar, vector or matrix (not void)
bool types_is_basic(const type_t* t);
// basic type, not bool
bool types_is_numeric(const type_t* t);
// int/uint scalar or vector
bool types_is_integer(const type_t* t);
// float/double scalar, vector or matrix
bool types_is_float(const type_t* t);
bool types_is_opaque(const type_t* t);
bool types_contains_opaque(const type_t* t);
// t contains the scalar kind (in vectors, matrices, arrays, structs)
bool types_contains_kind(const type_t* t, type_kind_t scalar);
// t is an array with an unsized dimension or a struct with such a member
bool types_has_unsized(const type_t* t);
// scalar kind of a basic type
type_kind_t types_base(const type_t* t);
// number of scalar components of a basic type (matrix: cols*rows)
int types_components(const type_t* t);
// rows of a matrix, size of a vector, 1 for a scalar
int types_rows(const type_t* t);
// columns of a matrix, 1 for other types
int types_cols(const type_t* t);
// same shape with another scalar kind (vec3 + TYPE_INT -> ivec3)
const type_t* types_with_base(types_t* ts, const type_t* t, type_kind_t scalar);
// column type of a matrix, scalar of a vector, element of an array
const type_t* types_index_result(const type_t* t);
// number of scalars in a flattened constant of type t (arrays and
// structs included), -1 for opaque, void or unsized types
int types_flat_size(const type_t* t);

// implicit conversion of section 4.1.10 (also t == to)
bool types_can_convert(const type_t* from, const type_t* to);
// rank of the conversion from -> to for overload resolution: 0 exact,
// 1 float to double, 2 int/uint to float, 3 int to uint,
// 4 int/uint to double, -1 none
int types_conversion_rank(const type_t* from, const type_t* to);

// memory layout of a type in a uniform or buffer block
typedef struct {
    int size;
    int align;
    int array_stride;   // arrays
    int matrix_stride;  // matrices and arrays of matrices
} type_layout_t;

// row_major: matrices are stored by rows; unsized arrays have size 0
type_layout_t types_layout(const type_t* t, layout_rule_t rule, bool row_major);

// constant values: all scalars of a value in one flat array, in the order
// of the type (array elements, struct members, matrix columns)
typedef union {
    bool b;
    int32_t i;
    uint32_t u;
    float f;
    double d;
} scalar_val_t;

typedef struct const_val_t {
    const type_t* type;
    int count;
    scalar_val_t* v;
} const_val_t;

const_val_t* types_new_const(arena_t* a, const type_t* t);
// scalar kind of the scalar at index i of a flattened value of type t
type_kind_t types_flat_kind(const type_t* t, int index);
// value as double / int64 for any scalar kind
double types_val_as_double(type_kind_t k, scalar_val_t v);
int64_t types_val_as_int(type_kind_t k, scalar_val_t v);
// convert a scalar value between scalar kinds (constructor rules)
scalar_val_t types_val_convert(type_kind_t from, type_kind_t to, scalar_val_t v);
// GLSL text of a constant, e.g. "vec2(1.0, 2.0)"
void types_put_const(strbuf_t* sb, const const_val_t* c);
