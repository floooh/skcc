// LLM maintained
// reflect: reflection data of shader stages and programs, the sokol-shdc
// resource rules and the backend bind slots. See .claude/spec/06-reflection.md.
#pragma once
#include "spirv/spv.h"
#include "front/sema.h"
#include "front/input.h"

enum {
    REFL_MAX_UBS = 8,
    REFL_MAX_VIEWS = 32,
    REFL_MAX_SAMPLERS = 14,
    REFL_MAX_PAIRS = 32,
    REFL_MAX_ATTRS = 16,
};

typedef enum {
    REFL_BASE_INVALID,
    REFL_BASE_BOOL,
    REFL_BASE_INT,
    REFL_BASE_UINT,
    REFL_BASE_FLOAT,
    REFL_BASE_INT64,
    REFL_BASE_UINT64,
    REFL_BASE_STRUCT,
} refl_base_t;

// type of an attribute or a struct member (same data as sokol-shdc refl::Type)
typedef struct refl_type_t refl_type_t;
struct refl_type_t {
    str_t name;
    refl_base_t base;
    int cols;               // 1 for scalars and vectors
    int rows;               // vector size (1 for scalars)
    str_t struct_name;
    int offset;
    int size;
    int align;
    bool is_array;
    int array_count;        // 0 for runtime arrays
    int array_stride;
    int matrix_stride;
    refl_type_t* items;     // struct members
    int num_items;
};

typedef enum {
    REFL_IMAGE_INVALID,
    REFL_IMAGE_2D,
    REFL_IMAGE_CUBE,
    REFL_IMAGE_3D,
    REFL_IMAGE_ARRAY,
} refl_image_type_t;

typedef struct {
    int slot;               // location, -1: unused
    str_t name;
    refl_type_t type;
} refl_attr_t;

typedef struct {
    stage_t stage;
    int slot;
    str_t name;             // block name
    str_t inst_name;        // instance name, "_<id>" for anonymous blocks
    bool flattened;         // GLSL: one vec4/ivec4 array
    refl_type_t layout;     // std140 layout of the members
    int hlsl_b, msl_buffer, wgsl_binding, spirv_binding;
    int wgsl_group, spirv_set;              // see spirv/slots.c
    uint32_t var;           // variable id in the stage module
} refl_ub_t;

typedef struct {
    stage_t stage;
    int slot;
    str_t name;
    refl_image_type_t type;
    sample_type_t sample_type;
    bool multisampled;
    int hlsl_t, msl_texture, wgsl_binding, spirv_binding;
    int wgsl_group, spirv_set;              // see spirv/slots.c
    uint32_t var;
} refl_texture_t;

typedef struct {
    stage_t stage;
    int slot;
    str_t name;
    sampler_type_t type;
    int hlsl_s, msl_sampler, wgsl_binding, spirv_binding;
    int wgsl_group, spirv_set;              // see spirv/slots.c
    uint32_t var;
} refl_sampler_t;

typedef struct {
    stage_t stage;
    int slot;
    str_t name;             // block name
    str_t inst_name;
    bool readonly;
    refl_type_t layout;     // std430 layout, one item: the runtime array of structs
    int hlsl_t, hlsl_u, msl_buffer, wgsl_binding, spirv_binding, glsl_binding;
    int wgsl_group, spirv_set;              // see spirv/slots.c
    uint32_t var;
} refl_sbuf_t;

typedef struct {
    stage_t stage;
    int slot;
    str_t name;
    refl_image_type_t type;
    uint32_t format;        // SPIR-V image format
    bool writeonly;
    int hlsl_u, msl_texture, wgsl_binding, spirv_binding, glsl_binding;
    int wgsl_group, spirv_set;              // see spirv/slots.c
    uint32_t var;
} refl_simg_t;

typedef struct {
    stage_t stage;
    int slot;               // per program
    str_t name;             // "<texture>_<sampler>"
    str_t tex_name;
    str_t smp_name;
    bool shadow;            // used with a depth comparison
    uint32_t tex_var;
    uint32_t smp_var;
} refl_pair_t;

typedef struct {
    ARR(refl_ub_t) ubs;
    ARR(refl_sbuf_t) sbufs;
    ARR(refl_simg_t) simgs;
    ARR(refl_texture_t) textures;
    ARR(refl_sampler_t) samplers;
    ARR(refl_pair_t) pairs;
} refl_bindings_t;

typedef struct {
    stage_t stage;
    int snippet;
    str_t snippet_name;
    refl_attr_t inputs[REFL_MAX_ATTRS];     // index: location
    refl_attr_t outputs[REFL_MAX_ATTRS];
    refl_bindings_t bindings;
    int wg_size[3];
    int max_fs_output;
} refl_stage_t;

typedef struct {
    str_t name;
    src_loc_t loc;
    const refl_stage_t* stages[STAGE_NUM];  // NULL: stage not used
    refl_bindings_t bindings;
} refl_program_t;

typedef struct {
    ARR(refl_program_t) programs;
    refl_bindings_t bindings;               // all programs
    ARR(refl_type_t) sbuf_structs;          // storage buffer item structs, by name
} refl_t;

// reflection of one stage module; the sema gives the missing bindings
bool refl_stage(refl_stage_t* out, arena_t* a, diag_t* d, const spv_module_t* m, const sema_t* sema, const input_t* inp, int snippet);
// merge and check the programs; stages[i][k]: stage k of program i (NULL when unused)
bool refl_programs(refl_t* out, arena_t* a, diag_t* d, const input_t* inp, const refl_stage_t* (*stages)[STAGE_NUM]);

// lookups in bindings, NULL when not found
const refl_ub_t* refl_find_ub(const refl_bindings_t* b, uint32_t var);
const refl_texture_t* refl_find_texture(const refl_bindings_t* b, uint32_t var);
const refl_sampler_t* refl_find_sampler(const refl_bindings_t* b, uint32_t var);
const refl_sbuf_t* refl_find_sbuf(const refl_bindings_t* b, uint32_t var);
const refl_simg_t* refl_find_simg(const refl_bindings_t* b, uint32_t var);
const refl_pair_t* refl_find_pair(const refl_bindings_t* b, uint32_t tex_var, uint32_t smp_var);

// GLSL type name as sokol-shdc writes it ("vec4", "mat2x3", "INVALID")
const char* refl_type_glsl(const refl_type_t* t);
// sokol_gfx names
const char* refl_image_type_name(refl_image_type_t t);
const char* refl_pixel_format_name(uint32_t format);   // NULL: not a storage format
// text dump for tests and --x-stop-after reflect
void refl_dump(const refl_t* r, strbuf_t* sb);
