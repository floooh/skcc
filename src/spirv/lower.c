// LLM maintained
#include "spirv/lower.h"
#include "front/lex.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CHAIN (16)
#define MAX_ARGS (16)

// memory layout of a type in a block
enum {
    RULE_NONE,
    RULE_STD140,
    RULE_STD430,
};

typedef struct {
    const type_t* t;
    uint8_t rule;
    bool rm;
    uint32_t format;
    uint32_t id;
} tentry_t;

// value of a symbol
typedef struct {
    uint32_t ptr;           // pointer to the variable, 0: none
    uint32_t value;         // specialization constant or function id
    spv_storage_class_t sc;
    uint8_t rule;
    uint32_t format;        // images
} var_t;

typedef struct {
    uint32_t brk;
    uint32_t cont;          // 0 for a switch
} target_t;

typedef struct {
    ast_node_t* decl;
    sym_t* sym;
} global_init_t;

typedef struct {
    sema_t* s;
    arena_t* a;
    diag_t* d;
    spv_module_t* m;
    types_t* ts;
    ARR(tentry_t) tcache;
    ARR(var_t) vars;            // by sym id
    ARR(int) preds;             // by label id: number of branches to the label
    ARR(uint32_t) iface;
    ARR(global_init_t) inits;
    ARR(target_t) targets;
    bool used_loc[2][256];      // explicit locations: inputs, outputs
    uint32_t wg_size;           // gl_WorkGroupSize spec constant, 0: none
    // current function
    spv_func_t* fn;
    spv_block_t* blk;           // NULL: the code is unreachable
    spv_list_t fvars;           // function variables, go to the first block
    bool ok;
} lw_t;

// access path to an object: variable, access chain indices, swizzle
typedef struct {
    bool is_value;              // not addressable, value holds the result
    uint32_t value;
    uint32_t base;
    spv_storage_class_t sc;
    const type_t* t;            // type of the object (the vector for a swizzle)
    uint8_t rule;
    bool rm;
    uint32_t format;
    int num_idx;
    uint32_t idx[MAX_CHAIN];
    int last_member;            // literal of the last index when it is a struct member, -1
    int swz_len;
    uint8_t swz[4];
} lval_t;

static uint32_t expr(lw_t* l, ast_node_t* n);
static bool is_const_inst(lw_t* l, uint32_t id);
static void stmt(lw_t* l, ast_node_t* n);
static bool lval(lw_t* l, ast_node_t* n, lval_t* out);

static void error(lw_t* l, src_loc_t loc, const char* fmt, const char* arg) {
    diag_error(l->d, loc, fmt, arg);
    l->ok = false;
}

static var_t* var(lw_t* l, const sym_t* s) {
    while (l->vars.len <= s->id) {
        var_t v;
        memset(&v, 0, sizeof(v));
        arr_push(l->a, &l->vars, v);
    }
    return &l->vars.items[s->id];
}

// --- instructions ---

#define OPS(...) (const uint32_t[]){ __VA_ARGS__ }, (int)(sizeof((uint32_t[]){ __VA_ARGS__ }) / sizeof(uint32_t))

static uint32_t emit(lw_t* l, uint16_t op, uint32_t type, const uint32_t* ops, int n) {
    SKCC_ASSERT(l->blk);
    uint32_t id = spv_new_id(l->m);
    spv_emit(l->m, l->blk, op, type, id, ops, n);
    return id;
}

static void emit0(lw_t* l, uint16_t op, const uint32_t* ops, int n) {
    SKCC_ASSERT(l->blk);
    spv_emit(l->m, l->blk, op, 0, 0, ops, n);
}

static uint32_t ext(lw_t* l, uint32_t type, spv_glsl_t inst, const uint32_t* args, int n) {
    uint32_t ops[2 + MAX_ARGS] = { spv_glsl_ext(l->m), (uint32_t)inst };
    SKCC_ASSERT(n <= MAX_ARGS);
    for (int i = 0; i < n; i++) {
        ops[2 + i] = args[i];
    }
    return emit(l, SPV_OP_EXT_INST, type, ops, 2 + n);
}

static uint32_t new_label(lw_t* l) {
    uint32_t id = spv_new_id(l->m);
    while (l->preds.len <= (int)id) {
        arr_push(l->a, &l->preds, 0);
    }
    return id;
}

static void begin(lw_t* l, uint32_t label) {
    l->blk = spv_block_new(l->m, l->fn, label);
}

// a merge block that nothing branches to only has OpUnreachable
static void begin_merge(lw_t* l, uint32_t label) {
    begin(l, label);
    if (l->preds.items[label] == 0) {
        emit0(l, SPV_OP_UNREACHABLE, 0, 0);
        l->blk = 0;
    }
}

static void branch(lw_t* l, uint32_t target) {
    if (l->blk) {
        emit0(l, SPV_OP_BRANCH, OPS(target));
        l->preds.items[target]++;
        l->blk = 0;
    }
}

static void branch_cond(lw_t* l, uint32_t cond, uint32_t t, uint32_t f) {
    emit0(l, SPV_OP_BRANCH_CONDITIONAL, OPS(cond, t, f));
    l->preds.items[t]++;
    l->preds.items[f]++;
    l->blk = 0;
}

// --- types ---

// SPIRV-Cross GLSL reserved names (CompilerGLSL::replace_illegal_names), sorted,
// sokol-shdc gives them a '_' prefix in members and vertex in/outs
static const char* shdc_reserved[] = {
    "EmitStreamVertex", "EmitVertex", "EndPrimitive", "EndStreamPrimitive", "abs", "acos", "acosh", "active", "all",
    "any", "asin", "asinh", "asm", "atan", "atanh", "atomicAdd", "atomicCompSwap", "atomicCounter",
    "atomicCounterDecrement", "atomicCounterIncrement", "atomicExchange", "atomicMax", "atomicMin", "atomicOr",
    "atomicXor", "atomic_uint", "attribute", "bitCount", "bitfieldExtract", "bitfieldInsert", "bitfieldReverse", "bool",
    "break", "buffer", "bvec2", "bvec3", "bvec4", "case", "cast", "ceil", "centroid", "class", "coherent", "common",
    "const", "continue", "cos", "cosh", "cross", "dFdx", "dFdxCoarse", "dFdxFine", "dFdy", "dFdyCoarse", "dFdyFine",
    "default", "degrees", "discard", "distance", "dmat2", "dmat2x2", "dmat2x3", "dmat2x4", "dmat3", "dmat3x2",
    "dmat3x3", "dmat3x4", "dmat4", "dmat4x2", "dmat4x3", "dmat4x4", "do", "dot", "double", "dvec2", "dvec3", "dvec4",
    "else", "enum", "equal", "exp", "exp2", "extern", "external", "faceforward", "false", "filter", "findLSB",
    "findMSB", "fixed", "flat", "float", "float16BitsToInt16", "float16BitsToUint16", "floatBitsToInt",
    "floatBitsToUint", "floor", "fma", "for", "fract", "frexp", "fvec2", "fvec3", "fvec4", "fwidth", "fwidthCoarse",
    "fwidthFine", "goto", "greaterThan", "greaterThanEqual", "groupMemoryBarrier", "half", "highp", "hvec2", "hvec3",
    "hvec4", "if", "iimage1D", "iimage1DArray", "iimage2D", "iimage2DArray", "iimage2DMS", "iimage2DMSArray",
    "iimage2DRect", "iimage3D", "iimageBuffer", "iimageCube", "iimageCubeArray", "image1D", "image1DArray", "image2D",
    "image2DArray", "image2DMS", "image2DMSArray", "image2DRect", "image3D", "imageAtomicAdd", "imageAtomicAnd",
    "imageAtomicCompSwap", "imageAtomicExchange", "imageAtomicMax", "imageAtomicMin", "imageAtomicOr", "imageAtomicXor",
    "imageBuffer", "imageCube", "imageCubeArray", "imageLoad", "imageSamples", "imageSize", "imageStore",
    "imulExtended", "in", "inline", "inout", "input", "int", "int16BitsToFloat16", "intBitsToFloat", "interface",
    "interpolateAtCentroid", "interpolateAtOffset", "interpolateAtSample", "invariant", "inverse", "inversesqrt",
    "isampler1D", "isampler1DArray", "isampler2D", "isampler2DArray", "isampler2DMS", "isampler2DMSArray",
    "isampler2DRect", "isampler3D", "isamplerBuffer", "isamplerCube", "isamplerCubeArray", "isinf", "isnan", "ivec2",
    "ivec3", "ivec4", "layout", "ldexp", "length", "lessThan", "lessThanEqual", "log", "log2", "long", "lowp", "mat2",
    "mat2x2", "mat2x3", "mat2x4", "mat3", "mat3x2", "mat3x3", "mat3x4", "mat4", "mat4x2", "mat4x3", "mat4x4",
    "matrixCompMult", "max", "mediump", "memoryBarrier", "memoryBarrierAtomicCounter", "memoryBarrierBuffer",
    "memoryBarrierImage", "memoryBarrierShared", "min", "mix", "mod", "modf", "namespace", "noinline", "noise",
    "noise1", "noise2", "noise3", "noise4", "noperspective", "normalize", "not", "notEqual", "out", "outerProduct",
    "output", "packDouble2x32", "packHalf2x16", "packInt2x16", "packInt4x16", "packSnorm2x16", "packSnorm4x8",
    "packUint2x16", "packUint4x16", "packUnorm2x16", "packUnorm4x8", "packed", "partition", "patch", "pow", "precise",
    "precision", "public", "radians", "readonly", "reflect", "refract", "resource", "restrict", "return", "round",
    "roundEven", "sample", "sampler1D", "sampler1DArray", "sampler1DArrayShadow", "sampler1DShadow", "sampler2D",
    "sampler2DArray", "sampler2DArrayShadow", "sampler2DMS", "sampler2DMSArray", "sampler2DRect", "sampler2DRectShadow",
    "sampler2DShadow", "sampler3D", "sampler3DRect", "samplerBuffer", "samplerCube", "samplerCubeArray",
    "samplerCubeArrayShadow", "samplerCubeShadow", "shared", "short", "sign", "sin", "sinh", "sizeof", "smooth",
    "smoothstep", "sqrt", "static", "step", "struct", "subroutine", "superp", "switch", "tan", "tanh", "template",
    "texelFetch", "texelFetchOffset", "texture", "textureGather", "textureGatherOffset", "textureGatherOffsets",
    "textureGrad", "textureGradOffset", "textureLod", "textureLodOffset", "textureOffset", "textureProj",
    "textureProjGrad", "textureProjGradOffset", "textureProjLod", "textureProjLodOffset", "textureProjOffset",
    "textureQueryLevels", "textureQueryLod", "textureSamples", "textureSize", "this", "transpose", "true", "trunc",
    "typedef", "uaddCarry", "uimage1D", "uimage1DArray", "uimage2D", "uimage2DArray", "uimage2DMS", "uimage2DMSArray",
    "uimage2DRect", "uimage3D", "uimageBuffer", "uimageCube", "uimageCubeArray", "uint", "uint16BitsToFloat16",
    "uintBitsToFloat", "umulExtended", "uniform", "union", "unpackDouble2x32", "unpackHalf2x16", "unpackInt2x16",
    "unpackInt4x16", "unpackSnorm2x16", "unpackSnorm4x8", "unpackUint2x16", "unpackUint4x16", "unpackUnorm2x16",
    "unpackUnorm4x8", "unsigned", "usampler1D", "usampler1DArray", "usampler2D", "usampler2DArray", "usampler2DMS",
    "usampler2DMSArray", "usampler2DRect", "usampler3D", "usamplerBuffer", "usamplerCube", "usamplerCubeArray", "using",
    "usubBorrow", "uvec2", "uvec3", "uvec4", "varying", "vec2", "vec3", "vec4", "void", "volatile", "while",
    "writeonly",
};

static int cmp_reserved(const void* key, const void* item) {
    return strcmp((const char*)key, *(const char* const*)item);
}

// name with the sokol-shdc '_' prefix when it is reserved
static str_t shdc_name(lw_t* l, str_t name) {
    char buf[32];
    if ((name.len == 0) || (name.len >= (int)sizeof(buf))) {
        return name;
    }
    memcpy(buf, name.ptr, (size_t)name.len);
    buf[name.len] = 0;
    if (!bsearch(buf, shdc_reserved, SKCC_COUNTOF(shdc_reserved), sizeof(shdc_reserved[0]), cmp_reserved)) {
        return name;
    }
    return str_fmt(l->a, "_%.*s", STR_ARG(name));
}

static uint32_t ty_full(lw_t* l, const type_t* t, uint8_t rule, bool rm, uint32_t format);

static uint32_t ty(lw_t* l, const type_t* t) {
    return ty_full(l, t, RULE_NONE, false, 0);
}

static uint8_t rule_of(layout_rule_t r) {
    return (r == LAYOUT_STD140) ? RULE_STD140 : RULE_STD430;
}

static layout_rule_t layout_of(uint8_t rule) {
    return (rule == RULE_STD140) ? LAYOUT_STD140 : LAYOUT_STD430;
}

static spv_dim_t dim_of(type_dim_t d) {
    switch (d) {
        case DIM_1D: return SPV_DIM_1D;
        case DIM_2D: return SPV_DIM_2D;
        case DIM_3D: return SPV_DIM_3D;
        case DIM_CUBE: return SPV_DIM_CUBE;
        case DIM_RECT: return SPV_DIM_RECT;
        case DIM_BUFFER: return SPV_DIM_BUFFER;
        default: return SPV_DIM_SUBPASS_DATA;
    }
}

static uint32_t image_type(lw_t* l, const type_t* t, uint32_t format) {
    bool storage = (t->kind == TYPE_IMAGE) || (t->kind == TYPE_SUBPASS);
    spv_module_t* m = l->m;
    switch (t->dim) {
        case DIM_1D:
            spv_capability(m, storage ? SPV_CAP_IMAGE_1D : SPV_CAP_SAMPLED_1D);
            break;
        case DIM_RECT:
            spv_capability(m, storage ? SPV_CAP_IMAGE_RECT : SPV_CAP_SAMPLED_RECT);
            break;
        case DIM_BUFFER:
            spv_capability(m, storage ? SPV_CAP_IMAGE_BUFFER : SPV_CAP_SAMPLED_BUFFER);
            break;
        case DIM_CUBE:
            if (t->arrayed) {
                spv_capability(m, storage ? SPV_CAP_IMAGE_CUBE_ARRAY : SPV_CAP_SAMPLED_CUBE_ARRAY);
            }
            break;
        case DIM_SUBPASS:
            spv_capability(m, SPV_CAP_INPUT_ATTACHMENT);
            break;
        default:
            break;
    }
    if ((t->kind == TYPE_IMAGE) && t->ms) {
        spv_capability(m, t->arrayed ? SPV_CAP_IMAGE_MS_ARRAY : SPV_CAP_STORAGE_IMAGE_MULTISAMPLE);
    }
    uint32_t sampled = ty(l, t->elem);
    uint32_t depth = ((t->kind == TYPE_SAMPLED) && t->shadow) ? 1 : 0;
    uint32_t ops[7] = { sampled, (uint32_t)dim_of(t->dim), depth, t->arrayed ? 1u : 0u, t->ms ? 1u : 0u, storage ? 2u : 1u, format };
    return spv_type(m, SPV_OP_TYPE_IMAGE, ops, 7);
}

// innermost element of an array type
static const type_t* array_base(const type_t* t) {
    while (t->kind == TYPE_ARRAY) {
        t = t->elem;
    }
    return t;
}

static void decorate_member_layout(lw_t* l, uint32_t sid, int i, const type_t* mt, uint8_t rule, bool rm, int offset) {
    spv_member_decorate(l->m, sid, i, SPV_DECO_OFFSET, OPS((uint32_t)offset));
    if (array_base(mt)->kind == TYPE_MATRIX) {
        type_layout_t ml = types_layout(mt, layout_of(rule), rm);
        spv_member_decorate(l->m, sid, i, rm ? SPV_DECO_ROW_MAJOR : SPV_DECO_COL_MAJOR, 0, 0);
        spv_member_decorate(l->m, sid, i, SPV_DECO_MATRIX_STRIDE, OPS((uint32_t)ml.matrix_stride));
    }
}

static uint32_t struct_type(lw_t* l, const type_t* t, uint8_t rule, bool rm) {
    uint32_t* mids = ARENA_NEW_N(l->a, uint32_t, SKCC_MAX(t->num_members, 1));
    for (int i = 0; i < t->num_members; i++) {
        bool mrm = t->is_block ? t->members[i].row_major : rm;
        mids[i] = ty_full(l, t->members[i].type, rule, mrm, 0);
    }
    uint32_t id = spv_type_distinct(l->m, SPV_OP_TYPE_STRUCT, mids, t->num_members);
    if (t->name.len > 0) {
        // block names stay: reflection finds the bindings by the source name
        spv_name(l->m, id, t->is_block ? t->name : shdc_name(l, t->name));
    }
    int offset = 0;
    for (int i = 0; i < t->num_members; i++) {
        spv_member_name(l->m, id, i, shdc_name(l, t->members[i].name));
        if (rule != RULE_NONE) {
            bool mrm = t->is_block ? t->members[i].row_major : rm;
            int moff = 0;
            if (t->is_block) {
                moff = t->members[i].offset;
            } else {
                type_layout_t ml = types_layout(t->members[i].type, layout_of(rule), mrm);
                offset = (offset + ml.align - 1) / ml.align * ml.align;
                moff = offset;
                offset += ml.size;
            }
            decorate_member_layout(l, id, i, t->members[i].type, rule, mrm, moff);
        }
    }
    return id;
}

static uint32_t ty_full(lw_t* l, const type_t* t, uint8_t rule, bool rm, uint32_t format) {
    spv_module_t* m = l->m;
    switch (t->kind) {
        case TYPE_VOID: return spv_type_void(m);
        case TYPE_BOOL: return (rule != RULE_NONE) ? spv_type_int(m, false) : spv_type_bool(m);
        case TYPE_INT: return spv_type_int(m, true);
        case TYPE_UINT: return spv_type_int(m, false);
        case TYPE_FLOAT: return spv_type_float(m, 32);
        case TYPE_DOUBLE: return spv_type_float(m, 64);
        case TYPE_VECTOR: return spv_type_vector(m, ty_full(l, t->elem, rule, rm, 0), t->count);
        case TYPE_MATRIX: return spv_type(m, SPV_OP_TYPE_MATRIX, OPS(ty(l, t->elem), (uint32_t)t->count));
        case TYPE_SAMPLER: return spv_type(m, SPV_OP_TYPE_SAMPLER, 0, 0);
        case TYPE_TEXTURE:
        case TYPE_IMAGE:
        case TYPE_SUBPASS:
            return image_type(l, t, format);
        case TYPE_SAMPLED: return spv_type(m, SPV_OP_TYPE_SAMPLED_IMAGE, OPS(image_type(l, t, 0)));
        default:
            break;
    }
    for (int i = 0; i < l->tcache.len; i++) {
        const tentry_t* e = &l->tcache.items[i];
        if ((e->t == t) && (e->rule == rule) && (e->rm == rm) && (e->format == format)) {
            return e->id;
        }
    }
    uint32_t id = 0;
    if (t->kind == TYPE_ARRAY) {
        uint32_t elem = ty_full(l, t->elem, rule, rm, format);
        bool opaque = types_is_opaque(array_base(t)) || array_base(t)->is_block;
        if ((rule == RULE_NONE) || opaque) {
            id = (t->count == 0) ? spv_type(m, SPV_OP_TYPE_RUNTIME_ARRAY, OPS(elem))
                                 : spv_type(m, SPV_OP_TYPE_ARRAY, OPS(elem, spv_const_uint(m, (uint32_t)t->count)));
        } else {
            id = (t->count == 0) ? spv_type_distinct(m, SPV_OP_TYPE_RUNTIME_ARRAY, OPS(elem))
                                 : spv_type_distinct(m, SPV_OP_TYPE_ARRAY, OPS(elem, spv_const_uint(m, (uint32_t)t->count)));
            spv_decorate1(m, id, SPV_DECO_ARRAY_STRIDE, (uint32_t)types_layout(t, layout_of(rule), rm).array_stride);
        }
    } else {
        SKCC_ASSERT(t->kind == TYPE_STRUCT);
        id = struct_type(l, t, rule, rm);
    }
    tentry_t e = { t, rule, rm, format, id };
    arr_push(l->a, &l->tcache, e);
    return id;
}

static uint32_t ptr_type(lw_t* l, spv_storage_class_t sc, uint32_t type) {
    return spv_type_pointer(l->m, sc, type);
}

static const type_t* bool_t(lw_t* l) {
    return types_scalar(l->ts, TYPE_BOOL);
}

// --- constants ---

static uint32_t const_scalar(lw_t* l, type_kind_t k, scalar_val_t v) {
    spv_module_t* m = l->m;
    switch (k) {
        case TYPE_BOOL: return spv_const_bool(m, v.b);
        case TYPE_INT: return spv_const_int(m, v.i);
        case TYPE_UINT: return spv_const_uint(m, v.u);
        case TYPE_FLOAT: return spv_const_float(m, v.f);
        case TYPE_DOUBLE: {
            uint64_t bits;
            memcpy(&bits, &v.d, 8);
            return spv_constant(m, SPV_OP_CONSTANT, spv_type_float(m, 64), OPS((uint32_t)bits, (uint32_t)(bits >> 32)));
        }
        default:
            SKCC_UNREACHABLE();
            return 0;
    }
}

static uint32_t const_flat(lw_t* l, const type_t* t, const scalar_val_t* v, int* pos) {
    if (types_is_scalar(t)) {
        return const_scalar(l, t->kind, v[(*pos)++]);
    }
    int n = 0;
    const type_t* et = 0;
    switch (t->kind) {
        case TYPE_VECTOR:
        case TYPE_MATRIX:
        case TYPE_ARRAY:
            n = t->count;
            et = t->elem;
            break;
        case TYPE_STRUCT:
            n = t->num_members;
            break;
        default:
            SKCC_UNREACHABLE();
            break;
    }
    uint32_t* ids = ARENA_NEW_N(l->a, uint32_t, SKCC_MAX(n, 1));
    for (int i = 0; i < n; i++) {
        ids[i] = const_flat(l, et ? et : t->members[i].type, v, pos);
    }
    return spv_constant(l->m, SPV_OP_CONSTANT_COMPOSITE, ty(l, t), ids, n);
}

static uint32_t const_of(lw_t* l, const const_val_t* cv) {
    int pos = 0;
    return const_flat(l, cv->type, cv->v, &pos);
}

static scalar_val_t num_val(type_kind_t k, double d) {
    scalar_val_t v;
    memset(&v, 0, sizeof(v));
    switch (k) {
        case TYPE_BOOL: v.b = (d != 0.0); break;
        case TYPE_INT: v.i = (int32_t)d; break;
        case TYPE_UINT: v.u = (uint32_t)d; break;
        case TYPE_FLOAT: v.f = (float)d; break;
        case TYPE_DOUBLE: v.d = d; break;
        default: SKCC_UNREACHABLE(); break;
    }
    return v;
}

// scalar or vector constant with all components = d
static uint32_t const_fill(lw_t* l, const type_t* t, double d) {
    uint32_t s = const_scalar(l, types_base(t), num_val(types_base(t), d));
    if (types_is_scalar(t)) {
        return s;
    }
    SKCC_ASSERT(types_is_vector(t));
    uint32_t ids[4] = { s, s, s, s };
    return spv_constant(l->m, SPV_OP_CONSTANT_COMPOSITE, ty(l, t), ids, t->count);
}

// --- value helpers ---

static uint32_t extract(lw_t* l, uint32_t type, uint32_t v, int i) {
    return emit(l, SPV_OP_COMPOSITE_EXTRACT, type, OPS(v, (uint32_t)i));
}

static uint32_t construct(lw_t* l, uint32_t type, const uint32_t* ids, int n) {
    return emit(l, SPV_OP_COMPOSITE_CONSTRUCT, type, ids, n);
}

// vector of n copies of a scalar
static uint32_t splat(lw_t* l, const type_t* vt, uint32_t s) {
    uint32_t ids[4] = { s, s, s, s };
    return construct(l, ty(l, vt), ids, vt->count);
}

// scalar to the shape of t (vector), other values unchanged
static uint32_t splat_to(lw_t* l, const type_t* vt, const type_t* st, uint32_t v) {
    if (types_is_vector(vt) && types_is_scalar(st)) {
        return splat(l, types_vector(l->ts, st->kind, vt->count), v);
    }
    return v;
}

static uint32_t swizzle_value(lw_t* l, uint32_t v, const type_t* vt, const uint8_t* swz, int n) {
    const type_t* rt = types_vector(l->ts, types_base(vt), n);
    if (n == 1) {
        return types_is_scalar(vt) ? v : extract(l, ty(l, rt), v, swz[0]);
    }
    if (types_is_scalar(vt)) {
        return splat(l, rt, v);
    }
    uint32_t ops[6] = { v, v };
    for (int i = 0; i < n; i++) {
        ops[2 + i] = swz[i];
    }
    return emit(l, SPV_OP_VECTOR_SHUFFLE, ty(l, rt), ops, 2 + n);
}

// scalar component i of a basic value
static uint32_t component(lw_t* l, uint32_t v, const type_t* t, int i) {
    uint32_t st = ty(l, types_scalar(l->ts, types_base(t)));
    if (types_is_scalar(t)) {
        return v;
    }
    if (types_is_vector(t)) {
        return extract(l, st, v, i);
    }
    int rows = types_rows(t);
    return emit(l, SPV_OP_COMPOSITE_EXTRACT, st, OPS(v, (uint32_t)(i / rows), (uint32_t)(i % rows)));
}

static uint32_t local_var(lw_t* l, uint32_t type, str_t name) {
    uint32_t id = spv_new_id(l->m);
    uint32_t sc = SPV_SC_FUNCTION;
    spv_list_append(&l->fvars, spv_new_inst(l->m, SPV_OP_VARIABLE, ptr_type(l, SPV_SC_FUNCTION, type), id, &sc, 1));
    if (name.len > 0) {
        spv_name(l->m, id, name);
    }
    return id;
}

static uint32_t load(lw_t* l, uint32_t type, uint32_t ptr) {
    return emit(l, SPV_OP_LOAD, type, OPS(ptr));
}

static void store(lw_t* l, uint32_t ptr, uint32_t v) {
    emit0(l, SPV_OP_STORE, OPS(ptr, v));
}

// --- conversions ---

// convert between the logical form of a value and its form in a block
// (bool is uint in memory, arrays and structs have own decorated types)
static uint32_t convert_layout(lw_t* l, uint32_t v, const type_t* t, uint8_t rule, bool rm, bool to_mem) {
    if (rule == RULE_NONE) {
        return v;
    }
    if (types_is_basic(t)) {
        if (types_base(t) != TYPE_BOOL) {
            return v;
        }
        const type_t* ut = types_with_base(l->ts, t, TYPE_UINT);
        if (to_mem) {
            return emit(l, SPV_OP_SELECT, ty(l, ut), OPS(v, const_fill(l, ut, 1), const_fill(l, ut, 0)));
        }
        return emit(l, SPV_OP_I_NOT_EQUAL, ty(l, t), OPS(v, const_fill(l, ut, 0)));
    }
    if ((t->kind != TYPE_ARRAY) && (t->kind != TYPE_STRUCT)) {
        return v;
    }
    int n = (t->kind == TYPE_ARRAY) ? t->count : t->num_members;
    uint32_t* ids = ARENA_NEW_N(l->a, uint32_t, SKCC_MAX(n, 1));
    for (int i = 0; i < n; i++) {
        const type_t* et = (t->kind == TYPE_ARRAY) ? t->elem : t->members[i].type;
        bool erm = ((t->kind == TYPE_STRUCT) && t->is_block) ? t->members[i].row_major : rm;
        uint32_t src = to_mem ? ty(l, et) : ty_full(l, et, rule, erm, 0);
        uint32_t e = extract(l, src, v, i);
        ids[i] = convert_layout(l, e, et, rule, erm, to_mem);
    }
    return construct(l, to_mem ? ty_full(l, t, rule, rm, 0) : ty(l, t), ids, n);
}

static uint32_t convert(lw_t* l, uint32_t v, const type_t* from, const type_t* to) {
    if (from == to) {
        return v;
    }
    if (types_is_matrix(to)) {
        uint32_t cols[4];
        for (int c = 0; c < to->count; c++) {
            uint32_t col = extract(l, ty(l, from->elem), v, c);
            cols[c] = convert(l, col, from->elem, to->elem);
        }
        return construct(l, ty(l, to), cols, to->count);
    }
    type_kind_t kf = types_base(from);
    type_kind_t kt = types_base(to);
    uint32_t rt = ty(l, to);
    if (kf == kt) {
        return v;
    }
    if (kt == TYPE_BOOL) {
        bool fl = (kf == TYPE_FLOAT) || (kf == TYPE_DOUBLE);
        return emit(l, fl ? SPV_OP_F_ORD_NOT_EQUAL : SPV_OP_I_NOT_EQUAL, rt, OPS(v, const_fill(l, from, 0)));
    }
    if (kf == TYPE_BOOL) {
        return emit(l, SPV_OP_SELECT, rt, OPS(v, const_fill(l, to, 1), const_fill(l, to, 0)));
    }
    bool ff = (kf == TYPE_FLOAT) || (kf == TYPE_DOUBLE);
    bool tf = (kt == TYPE_FLOAT) || (kt == TYPE_DOUBLE);
    uint16_t op = 0;
    if (ff && tf) {
        op = SPV_OP_F_CONVERT;
    } else if (ff) {
        op = (kt == TYPE_INT) ? SPV_OP_CONVERT_F_TO_S : SPV_OP_CONVERT_F_TO_U;
    } else if (tf) {
        op = (kf == TYPE_INT) ? SPV_OP_CONVERT_S_TO_F : SPV_OP_CONVERT_U_TO_F;
    } else {
        op = SPV_OP_BITCAST;
    }
    return emit(l, op, rt, OPS(v));
}

// --- l-values ---

static uint32_t lval_ptr(lw_t* l, const lval_t* lv) {
    if (lv->num_idx == 0) {
        return lv->base;
    }
    uint32_t ops[1 + MAX_CHAIN] = { lv->base };
    for (int i = 0; i < lv->num_idx; i++) {
        ops[1 + i] = lv->idx[i];
    }
    uint32_t pt = ptr_type(l, lv->sc, ty_full(l, lv->t, lv->rule, lv->rm, lv->format));
    return emit(l, SPV_OP_ACCESS_CHAIN, pt, ops, 1 + lv->num_idx);
}

static uint32_t lval_load(lw_t* l, const lval_t* lv) {
    if (lv->is_value) {
        return lv->value;
    }
    uint32_t v = load(l, ty_full(l, lv->t, lv->rule, lv->rm, lv->format), lval_ptr(l, lv));
    v = convert_layout(l, v, lv->t, lv->rule, lv->rm, false);
    if (lv->swz_len > 0) {
        v = swizzle_value(l, v, lv->t, lv->swz, lv->swz_len);
    }
    return v;
}

static void lval_store(lw_t* l, const lval_t* lv, uint32_t v, src_loc_t loc) {
    if (lv->is_value) {
        error(l, loc, "%s", "this assignment target is not supported");
        return;
    }
    uint32_t ptr = lval_ptr(l, lv);
    if (lv->swz_len > 0) {
        uint32_t full = convert_layout(l, load(l, ty_full(l, lv->t, lv->rule, lv->rm, 0), ptr), lv->t, lv->rule, lv->rm, false);
        uint32_t ops[6] = { full, v };
        int n = lv->t->count;
        for (int i = 0; i < n; i++) {
            ops[2 + i] = (uint32_t)i;
            for (int k = 0; k < lv->swz_len; k++) {
                if (lv->swz[k] == i) {
                    ops[2 + i] = (uint32_t)(n + k);
                }
            }
        }
        v = emit(l, SPV_OP_VECTOR_SHUFFLE, ty(l, lv->t), ops, 2 + n);
    }
    store(l, ptr, convert_layout(l, v, lv->t, lv->rule, lv->rm, true));
}

static void lval_push(lw_t* l, lval_t* lv, uint32_t idx, src_loc_t loc) {
    if (lv->num_idx >= MAX_CHAIN) {
        error(l, loc, "%s", "access chain is too long");
        return;
    }
    lv->idx[lv->num_idx++] = idx;
    lv->last_member = -1;
}

static void lval_of_value(lval_t* lv, uint32_t v) {
    memset(lv, 0, sizeof(*lv));
    lv->is_value = true;
    lv->value = v;
}

// index into a value: constant indices extract, dynamic ones go through
// a temporary variable (vectors: OpVectorExtractDynamic)
static void index_value(lw_t* l, ast_node_t* n, uint32_t v, lval_t* out) {
    const type_t* ta = n->a->ty;
    const type_t* rt = n->ty;
    if (n->b->cval && (n->b->constness == AST_CONST_FULL)) {
        lval_of_value(out, extract(l, ty(l, rt), v, n->b->cval->v[0].i));
        return;
    }
    uint32_t idx = expr(l, n->b);
    if (types_is_vector(ta)) {
        lval_of_value(out, emit(l, SPV_OP_VECTOR_EXTRACT_DYNAMIC, ty(l, rt), OPS(v, idx)));
        return;
    }
    uint32_t tmp = local_var(l, ty(l, ta), STR(""));
    store(l, tmp, v);
    memset(out, 0, sizeof(*out));
    out->base = tmp;
    out->sc = SPV_SC_FUNCTION;
    out->t = rt;
    out->last_member = -1;
    out->idx[out->num_idx++] = idx;
}

static bool lval(lw_t* l, ast_node_t* n, lval_t* out) {
    switch (n->kind) {
        case AST_IDENT: {
            sym_t* s = n->sym;
            memset(out, 0, sizeof(*out));
            out->last_member = -1;
            if (s->block) {
                var_t* bv = var(l, s->block);
                out->base = bv->ptr;
                out->sc = bv->sc;
                out->rule = bv->rule;
                const type_t* bt = s->block->type;
                out->rm = (out->rule != RULE_NONE) && bt->members[s->member].row_major;
                out->t = s->type;
                out->idx[out->num_idx++] = spv_const_int(l->m, s->member);
                out->last_member = s->member;
                return true;
            }
            var_t* v = var(l, s);
            if (v->ptr == 0) {
                return false;
            }
            out->base = v->ptr;
            out->sc = v->sc;
            out->rule = v->rule;
            out->format = v->format;
            out->t = s->type;
            return true;
        }
        case AST_INDEX: {
            lval_t base;
            if (!lval(l, n->a, &base)) {
                index_value(l, n, expr(l, n->a), out);
                return true;
            }
            if (base.is_value) {
                index_value(l, n, base.value, out);
                return true;
            }
            if (base.swz_len > 0) {
                if (n->b->cval && (n->b->constness == AST_CONST_FULL)) {
                    int k = n->b->cval->v[0].i;
                    *out = base;
                    out->swz_len = 0;
                    out->t = n->ty;
                    lval_push(l, out, spv_const_int(l->m, base.swz[k]), n->loc);
                    return true;
                }
                index_value(l, n, lval_load(l, &base), out);
                return true;
            }
            *out = base;
            uint32_t idx = expr(l, n->b);
            out->t = n->ty;
            lval_push(l, out, idx, n->loc);
            return true;
        }
        case AST_FIELD: {
            lval_t base;
            bool ok = lval(l, n->a, &base);
            if (!ok || base.is_value) {
                uint32_t v = ok ? base.value : expr(l, n->a);
                if (n->member >= 0) {
                    lval_of_value(out, extract(l, ty(l, n->ty), v, n->member));
                } else {
                    lval_of_value(out, swizzle_value(l, v, n->a->ty, n->swizzle, n->swizzle_len));
                }
                return true;
            }
            *out = base;
            if (n->member >= 0) {
                const type_t* st = base.t;
                if (st->is_block && (base.rule != RULE_NONE)) {
                    out->rm = st->members[n->member].row_major;
                }
                out->t = n->ty;
                lval_push(l, out, spv_const_int(l->m, n->member), n->loc);
                out->last_member = n->member;
                return true;
            }
            uint8_t swz[4] = { 0 };
            for (int i = 0; i < n->swizzle_len; i++) {
                swz[i] = (base.swz_len > 0) ? base.swz[n->swizzle[i]] : n->swizzle[i];
            }
            if (types_is_scalar(base.t)) {
                // 'f.x' is 'f' itself; longer swizzles of a scalar are values
                if (n->swizzle_len > 1) {
                    lval_of_value(out, swizzle_value(l, lval_load(l, &base), base.t, swz, n->swizzle_len));
                }
                return true;
            }
            out->swz_len = 0;
            if (n->swizzle_len == 1) {
                out->t = n->ty;
                lval_push(l, out, spv_const_int(l->m, swz[0]), n->loc);
            } else {
                out->swz_len = n->swizzle_len;
                memcpy(out->swz, swz, 4);
            }
            return true;
        }
        default:
            return false;
    }
}

// --- operators ---

static uint16_t arith_op(int op, type_kind_t k) {
    bool fl = (k == TYPE_FLOAT) || (k == TYPE_DOUBLE);
    switch (op) {
        case TOK_PLUS: return fl ? SPV_OP_F_ADD : SPV_OP_I_ADD;
        case TOK_MINUS: return fl ? SPV_OP_F_SUB : SPV_OP_I_SUB;
        case TOK_STAR: return fl ? SPV_OP_F_MUL : SPV_OP_I_MUL;
        case TOK_SLASH: return fl ? SPV_OP_F_DIV : (k == TYPE_INT) ? SPV_OP_S_DIV : SPV_OP_U_DIV;
        case TOK_PERCENT: return (k == TYPE_INT) ? SPV_OP_S_MOD : SPV_OP_U_MOD;
        case TOK_AMP: return SPV_OP_BITWISE_AND;
        case TOK_PIPE: return SPV_OP_BITWISE_OR;
        case TOK_CARET: return SPV_OP_BITWISE_XOR;
        default: SKCC_UNREACHABLE(); return 0;
    }
}

static uint32_t compare_eq(lw_t* l, bool ne, const type_t* t, uint32_t a, uint32_t b) {
    uint32_t bt = ty(l, bool_t(l));
    if (types_is_scalar(t) || types_is_vector(t)) {
        type_kind_t k = types_base(t);
        uint16_t op = 0;
        if ((k == TYPE_FLOAT) || (k == TYPE_DOUBLE)) {
            op = ne ? SPV_OP_F_UNORD_NOT_EQUAL : SPV_OP_F_ORD_EQUAL;
        } else if (k == TYPE_BOOL) {
            op = ne ? SPV_OP_LOGICAL_NOT_EQUAL : SPV_OP_LOGICAL_EQUAL;
        } else {
            op = ne ? SPV_OP_I_NOT_EQUAL : SPV_OP_I_EQUAL;
        }
        if (types_is_scalar(t)) {
            return emit(l, op, bt, OPS(a, b));
        }
        uint32_t c = emit(l, op, ty(l, types_vector(l->ts, TYPE_BOOL, t->count)), OPS(a, b));
        return emit(l, ne ? SPV_OP_ANY : SPV_OP_ALL, bt, OPS(c));
    }
    int n = (t->kind == TYPE_STRUCT) ? t->num_members : t->count;
    uint32_t r = 0;
    for (int i = 0; i < n; i++) {
        const type_t* et = (t->kind == TYPE_STRUCT) ? t->members[i].type : t->elem;
        uint32_t c = compare_eq(l, ne, et, extract(l, ty(l, et), a, i), extract(l, ty(l, et), b, i));
        r = (i == 0) ? c : emit(l, ne ? SPV_OP_LOGICAL_OR : SPV_OP_LOGICAL_AND, bt, OPS(r, c));
    }
    return r;
}

static uint32_t binop(lw_t* l, int op, const type_t* rt, const type_t* ta, uint32_t a, const type_t* tb, uint32_t b) {
    uint32_t bt = ((op == TOK_XOR) || (op == TOK_LT) || (op == TOK_GT) || (op == TOK_LE) || (op == TOK_GE)) ? ty(l, bool_t(l)) : 0;
    type_kind_t k = types_is_basic(ta) ? types_base(ta) : TYPE_VOID;
    bool fl = (k == TYPE_FLOAT) || (k == TYPE_DOUBLE);
    switch (op) {
        case TOK_XOR:
            return emit(l, SPV_OP_LOGICAL_NOT_EQUAL, bt, OPS(a, b));
        case TOK_EQ:
        case TOK_NE:
            return compare_eq(l, op == TOK_NE, ta, a, b);
        case TOK_LT:
        case TOK_GT:
        case TOK_LE:
        case TOK_GE: {
            static const uint16_t ops[3][4] = {
                { SPV_OP_F_ORD_LESS_THAN, SPV_OP_F_ORD_GREATER_THAN, SPV_OP_F_ORD_LESS_THAN_EQUAL, SPV_OP_F_ORD_GREATER_THAN_EQUAL },
                { SPV_OP_S_LESS_THAN, SPV_OP_S_GREATER_THAN, SPV_OP_S_LESS_THAN_EQUAL, SPV_OP_S_GREATER_THAN_EQUAL },
                { SPV_OP_U_LESS_THAN, SPV_OP_U_GREATER_THAN, SPV_OP_U_LESS_THAN_EQUAL, SPV_OP_U_GREATER_THAN_EQUAL },
            };
            int row = fl ? 0 : (k == TYPE_INT) ? 1 : 2;
            int col = (op == TOK_LT) ? 0 : (op == TOK_GT) ? 1 : (op == TOK_LE) ? 2 : 3;
            uint32_t r = types_is_scalar(ta) ? bt : ty(l, types_vector(l->ts, TYPE_BOOL, ta->count));
            return emit(l, ops[row][col], r, OPS(a, b));
        }
        case TOK_SHL:
        case TOK_SHR: {
            b = splat_to(l, ta, tb, b);
            uint16_t sop = (op == TOK_SHL) ? SPV_OP_SHIFT_LEFT_LOGICAL : (k == TYPE_INT) ? SPV_OP_SHIFT_RIGHT_ARITHMETIC : SPV_OP_SHIFT_RIGHT_LOGICAL;
            return emit(l, sop, ty(l, rt), OPS(a, b));
        }
        default:
            break;
    }
    bool ma = types_is_matrix(ta);
    bool mb = types_is_matrix(tb);
    uint32_t r = ty(l, rt);
    if (op == TOK_STAR) {
        if (ma && mb) {
            return emit(l, SPV_OP_MATRIX_TIMES_MATRIX, r, OPS(a, b));
        }
        if (ma && types_is_vector(tb)) {
            return emit(l, SPV_OP_MATRIX_TIMES_VECTOR, r, OPS(a, b));
        }
        if (types_is_vector(ta) && mb) {
            return emit(l, SPV_OP_VECTOR_TIMES_MATRIX, r, OPS(a, b));
        }
        if (ma && types_is_scalar(tb)) {
            return emit(l, SPV_OP_MATRIX_TIMES_SCALAR, r, OPS(a, b));
        }
        if (types_is_scalar(ta) && mb) {
            return emit(l, SPV_OP_MATRIX_TIMES_SCALAR, r, OPS(b, a));
        }
        if (fl && types_is_vector(ta) && types_is_scalar(tb)) {
            return emit(l, SPV_OP_VECTOR_TIMES_SCALAR, r, OPS(a, b));
        }
        if (fl && types_is_scalar(ta) && types_is_vector(tb)) {
            return emit(l, SPV_OP_VECTOR_TIMES_SCALAR, r, OPS(b, a));
        }
    }
    uint16_t aop = arith_op(op, k);
    if (ma || mb) {
        const type_t* ct = rt->elem;
        uint32_t cols[4];
        for (int c = 0; c < rt->count; c++) {
            uint32_t ca = ma ? extract(l, ty(l, ct), a, c) : splat(l, ct, a);
            uint32_t cb = mb ? extract(l, ty(l, ct), b, c) : splat(l, ct, b);
            cols[c] = emit(l, aop, ty(l, ct), OPS(ca, cb));
        }
        return construct(l, r, cols, rt->count);
    }
    a = splat_to(l, rt, ta, a);
    b = splat_to(l, rt, tb, b);
    return emit(l, aop, r, OPS(a, b));
}

// no side effects and no out of bounds access: both operands can be evaluated
static bool is_simple(const ast_node_t* n) {
    if (n->cval && (n->constness == AST_CONST_FULL)) {
        return true;
    }
    switch (n->kind) {
        case AST_IDENT:
            return true;
        case AST_FIELD:
        case AST_CONVERT:
            return is_simple(n->a);
        case AST_INDEX:
            return is_simple(n->a) && n->b->cval && (n->b->constness == AST_CONST_FULL);
        case AST_UNARY:
            return (n->op != TOK_INC) && (n->op != TOK_DEC) && is_simple(n->a);
        case AST_BINARY:
            return (n->op != TOK_AND) && (n->op != TOK_OR) && is_simple(n->a) && is_simple(n->b);
        default:
            return false;
    }
}

// && and ||: the right operand only runs when needed (temporary variable)
static uint32_t logical(lw_t* l, ast_node_t* n) {
    uint32_t bt = ty(l, bool_t(l));
    bool is_and = (n->op == TOK_AND);
    uint32_t a = expr(l, n->a);
    if (is_simple(n->b)) {
        uint32_t b = expr(l, n->b);
        return emit(l, is_and ? SPV_OP_LOGICAL_AND : SPV_OP_LOGICAL_OR, bt, OPS(a, b));
    }
    uint32_t tmp = local_var(l, bt, STR(""));
    store(l, tmp, a);
    uint32_t merge = new_label(l);
    uint32_t rhs = new_label(l);
    emit0(l, SPV_OP_SELECTION_MERGE, OPS(merge, 0));
    if (is_and) {
        branch_cond(l, a, rhs, merge);
    } else {
        branch_cond(l, a, merge, rhs);
    }
    begin(l, rhs);
    store(l, tmp, expr(l, n->b));
    branch(l, merge);
    begin(l, merge);
    return load(l, bt, tmp);
}

static uint32_t ternary(lw_t* l, ast_node_t* n) {
    uint32_t c = expr(l, n->a);
    const type_t* t = n->ty;
    if ((types_is_scalar(t) || types_is_vector(t)) && is_simple(n->b) && is_simple(n->c)) {
        uint32_t b = expr(l, n->b);
        uint32_t e = expr(l, n->c);
        if (types_is_vector(t)) {
            c = splat(l, types_vector(l->ts, TYPE_BOOL, t->count), c);
        }
        return emit(l, SPV_OP_SELECT, ty(l, t), OPS(c, b, e));
    }
    bool is_void = (t->kind == TYPE_VOID);
    uint32_t tmp = is_void ? 0 : local_var(l, ty(l, t), STR(""));
    uint32_t merge = new_label(l);
    uint32_t lt = new_label(l);
    uint32_t lf = new_label(l);
    emit0(l, SPV_OP_SELECTION_MERGE, OPS(merge, 0));
    branch_cond(l, c, lt, lf);
    begin(l, lt);
    uint32_t v = expr(l, n->b);
    if (!is_void) {
        store(l, tmp, v);
    }
    branch(l, merge);
    begin(l, lf);
    v = expr(l, n->c);
    if (!is_void) {
        store(l, tmp, v);
    }
    branch(l, merge);
    begin(l, merge);
    return is_void ? 0 : load(l, ty(l, t), tmp);
}

static uint32_t negate(lw_t* l, const type_t* t, uint32_t v) {
    if (types_is_matrix(t)) {
        uint32_t cols[4];
        for (int c = 0; c < t->count; c++) {
            cols[c] = emit(l, SPV_OP_F_NEGATE, ty(l, t->elem), OPS(extract(l, ty(l, t->elem), v, c)));
        }
        return construct(l, ty(l, t), cols, t->count);
    }
    bool fl = (types_base(t) == TYPE_FLOAT) || (types_base(t) == TYPE_DOUBLE);
    return emit(l, fl ? SPV_OP_F_NEGATE : SPV_OP_S_NEGATE, ty(l, t), OPS(v));
}

static uint32_t unary(lw_t* l, ast_node_t* n) {
    const type_t* t = n->ty;
    switch (n->op) {
        case TOK_PLUS:
            return expr(l, n->a);
        case TOK_MINUS:
            return negate(l, t, expr(l, n->a));
        case TOK_NOT:
            return emit(l, SPV_OP_LOGICAL_NOT, ty(l, t), OPS(expr(l, n->a)));
        case TOK_TILDE:
            return emit(l, SPV_OP_NOT, ty(l, t), OPS(expr(l, n->a)));
        case TOK_INC:
        case TOK_DEC: {
            lval_t lv;
            if (!lval(l, n->a, &lv)) {
                SKCC_UNREACHABLE();
            }
            uint32_t old = lval_load(l, &lv);
            const type_t* st = types_scalar(l->ts, types_base(t));
            uint32_t one = const_scalar(l, st->kind, num_val(st->kind, 1));
            uint32_t nv = binop(l, (n->op == TOK_INC) ? TOK_PLUS : TOK_MINUS, t, t, old, st, one);
            lval_store(l, &lv, nv, n->loc);
            return (n->kind == AST_POSTFIX) ? old : nv;
        }
        default:
            SKCC_UNREACHABLE();
            return 0;
    }
}

static int compound_base_op(int op) {
    switch (op) {
        case TOK_PLUS_ASSIGN: return TOK_PLUS;
        case TOK_MINUS_ASSIGN: return TOK_MINUS;
        case TOK_STAR_ASSIGN: return TOK_STAR;
        case TOK_SLASH_ASSIGN: return TOK_SLASH;
        case TOK_PERCENT_ASSIGN: return TOK_PERCENT;
        case TOK_SHL_ASSIGN: return TOK_SHL;
        case TOK_SHR_ASSIGN: return TOK_SHR;
        case TOK_AMP_ASSIGN: return TOK_AMP;
        case TOK_PIPE_ASSIGN: return TOK_PIPE;
        case TOK_CARET_ASSIGN: return TOK_CARET;
        default: SKCC_UNREACHABLE(); return 0;
    }
}

static uint32_t assign(lw_t* l, ast_node_t* n) {
    lval_t lv;
    if (!lval(l, n->a, &lv)) {
        SKCC_UNREACHABLE();
    }
    uint32_t v = 0;
    if (n->op == TOK_ASSIGN) {
        v = expr(l, n->b);
    } else {
        uint32_t cur = lval_load(l, &lv);
        uint32_t b = expr(l, n->b);
        v = binop(l, compound_base_op(n->op), n->ty, n->a->ty, cur, n->b->ty, b);
    }
    lval_store(l, &lv, v, n->loc);
    return v;
}

// --- constructors ---

// scalar components of the arguments converted to kind k, up to max
static int gather_scalars(lw_t* l, ast_node_t* n, const uint32_t* vals, type_kind_t k, uint32_t* out, int max) {
    int num = 0;
    const type_t* st = types_scalar(l->ts, k);
    for (int i = 0; (i < n->list.len) && (num < max); i++) {
        const type_t* at = n->list.items[i]->ty;
        const type_t* ast = types_scalar(l->ts, types_base(at));
        int nc = types_components(at);
        for (int c = 0; (c < nc) && (num < max); c++) {
            out[num++] = convert(l, component(l, vals[i], at, c), ast, st);
        }
    }
    return num;
}

static uint32_t ctor_matrix(lw_t* l, ast_node_t* n, const uint32_t* vals) {
    const type_t* t = n->ty;
    const type_t* ct = t->elem;
    type_kind_t k = types_base(t);
    const type_t* st = types_scalar(l->ts, k);
    int cols = t->count;
    int rows = ct->count;
    uint32_t zero = const_scalar(l, k, num_val(k, 0));
    uint32_t one = const_scalar(l, k, num_val(k, 1));
    uint32_t colv[4];
    const type_t* at = n->list.items[0]->ty;
    if ((n->list.len == 1) && types_is_scalar(at)) {
        uint32_t s = convert(l, vals[0], at, st);
        for (int c = 0; c < cols; c++) {
            uint32_t comps[4];
            for (int r = 0; r < rows; r++) {
                comps[r] = (r == c) ? s : zero;
            }
            colv[c] = construct(l, ty(l, ct), comps, rows);
        }
        return construct(l, ty(l, t), colv, cols);
    }
    if ((n->list.len == 1) && types_is_matrix(at)) {
        const type_t* sct = types_with_base(l->ts, at->elem, k);
        for (int c = 0; c < cols; c++) {
            uint32_t comps[4];
            uint32_t col = 0;
            if (c < at->count) {
                col = convert(l, extract(l, ty(l, at->elem), vals[0], c), at->elem, sct);
                if (at->elem->count == rows) {
                    colv[c] = col;
                    continue;
                }
            }
            for (int r = 0; r < rows; r++) {
                if (col && (r < at->elem->count)) {
                    comps[r] = extract(l, ty(l, st), col, r);
                } else {
                    comps[r] = (r == c) ? one : zero;
                }
            }
            colv[c] = construct(l, ty(l, ct), comps, rows);
        }
        return construct(l, ty(l, t), colv, cols);
    }
    uint32_t sc[16];
    gather_scalars(l, n, vals, k, sc, cols * rows);
    for (int c = 0; c < cols; c++) {
        colv[c] = construct(l, ty(l, ct), sc + c * rows, rows);
    }
    return construct(l, ty(l, t), colv, cols);
}

static uint32_t sampler_ctor(lw_t* l, ast_node_t* n) {
    ast_node_t* tex = n->list.items[0];
    uint32_t it = ty(l, tex->ty);
    uint32_t tv = expr(l, tex);
    uint32_t sv = expr(l, n->list.items[1]);
    uint32_t st = spv_type(l->m, SPV_OP_TYPE_SAMPLED_IMAGE, OPS(it));
    return emit(l, SPV_OP_SAMPLED_IMAGE, st, OPS(tv, sv));
}

static uint32_t ctor(lw_t* l, ast_node_t* n) {
    const type_t* t = n->ty;
    if (t->kind == TYPE_SAMPLED) {
        return sampler_ctor(l, n);
    }
    int na = n->list.len;
    uint32_t* vals = ARENA_NEW_N(l->a, uint32_t, SKCC_MAX(na, 1));
    for (int i = 0; i < na; i++) {
        vals[i] = expr(l, n->list.items[i]);
    }
    if ((t->kind == TYPE_ARRAY) || (t->kind == TYPE_STRUCT)) {
        return construct(l, ty(l, t), vals, na);
    }
    const type_t* at = n->list.items[0]->ty;
    if ((n->constness == AST_CONST_SPEC) && types_is_vector(t) && (na == t->count)) {
        // vector of scalar (spec) constants: a spec constant composite
        bool ok = true;
        for (int i = 0; i < na; i++) {
            ok = ok && (n->list.items[i]->ty == t->elem) && is_const_inst(l, vals[i]);
        }
        if (ok) {
            return spv_constant(l->m, SPV_OP_SPEC_CONSTANT_COMPOSITE, ty(l, t), vals, na);
        }
    }
    type_kind_t k = types_base(t);
    const type_t* st = types_scalar(l->ts, k);
    if (types_is_scalar(t)) {
        return convert(l, component(l, vals[0], at, 0), types_scalar(l->ts, types_base(at)), t);
    }
    if (types_is_matrix(t)) {
        return ctor_matrix(l, n, vals);
    }
    if ((na == 1) && types_is_scalar(at)) {
        return splat(l, t, convert(l, vals[0], at, st));
    }
    // vector: whole vectors when they fit, else scalars
    uint32_t parts[4];
    int num_parts = 0;
    int num = 0;
    for (int i = 0; (i < na) && (num < t->count); i++) {
        const type_t* it = n->list.items[i]->ty;
        int nc = types_components(it);
        if (types_is_vector(it) && (num + nc <= t->count)) {
            parts[num_parts++] = convert(l, vals[i], it, types_with_base(l->ts, it, k));
            num += nc;
            continue;
        }
        const type_t* ist = types_scalar(l->ts, types_base(it));
        for (int c = 0; (c < nc) && (num < t->count); c++) {
            parts[num_parts++] = convert(l, component(l, vals[i], it, c), ist, st);
            num++;
        }
    }
    if (num_parts == 1) {
        return parts[0];    // a whole vector of the same size
    }
    return construct(l, ty(l, t), parts, num_parts);
}

// --- calls ---

static uint32_t user_call(lw_t* l, ast_node_t* n) {
    sym_t* f = n->sym;
    int na = n->list.len;
    uint32_t ops[1 + MAX_ARGS] = { var(l, f)->value };
    lval_t lvs[MAX_ARGS];
    uint32_t tmps[MAX_ARGS];
    for (int i = 0; i < na; i++) {
        ast_node_t* arg = n->list.items[i];
        const type_t* pt = f->params[i];
        uint32_t q = f->param_quals[i];
        tmps[i] = 0;
        if (types_contains_opaque(pt)) {
            if (!lval(l, arg, &lvs[i]) || lvs[i].is_value || (lvs[i].swz_len > 0)) {
                error(l, arg->loc, "%s", "opaque arguments must be variables (a sampler constructor must appear at the point of use)");
                return 0;
            }
            ops[1 + i] = lval_ptr(l, &lvs[i]);
            continue;
        }
        tmps[i] = local_var(l, ty(l, pt), STR("param"));
        if (q & (QUAL_OUT | QUAL_INOUT)) {
            if (!lval(l, arg, &lvs[i])) {
                SKCC_UNREACHABLE();
            }
            if (q & QUAL_INOUT) {
                store(l, tmps[i], lval_load(l, &lvs[i]));
            }
        } else {
            store(l, tmps[i], expr(l, arg));
        }
        ops[1 + i] = tmps[i];
    }
    uint32_t r = emit(l, SPV_OP_FUNCTION_CALL, ty(l, f->type), ops, 1 + na);
    for (int i = 0; i < na; i++) {
        if (tmps[i] && (f->param_quals[i] & (QUAL_OUT | QUAL_INOUT))) {
            const type_t* pt = f->params[i];
            uint32_t v = load(l, ty(l, pt), tmps[i]);
            lval_store(l, &lvs[i], convert(l, v, pt, n->list.items[i]->ty), n->loc);
        }
    }
    return (f->type->kind == TYPE_VOID) ? 0 : r;
}

static void store_out(lw_t* l, ast_node_t* arg, uint32_t v, const type_t* vt) {
    lval_t lv;
    if (!lval(l, arg, &lv)) {
        SKCC_UNREACHABLE();
    }
    lval_store(l, &lv, convert(l, v, vt, arg->ty), arg->loc);
}

// pointer of an l-value argument (atomics, interpolation, image atomics)
static uint32_t arg_ptr(lw_t* l, ast_node_t* arg, lval_t* lv) {
    if (!lval(l, arg, lv) || lv->is_value) {
        error(l, arg->loc, "%s", "argument must be a variable");
        return 0;
    }
    lval_t whole = *lv;
    whole.swz_len = 0;
    return lval_ptr(l, &whole);
}

typedef struct {
    uint32_t mask;
    uint32_t bias, lod, dx, dy, offset, sample;
    bool const_offset, offsets;
} imgops_t;

static int put_imgops(const imgops_t* io, uint32_t* ops, int n) {
    if (io->mask == 0) {
        return n;
    }
    ops[n++] = io->mask;
    if (io->mask & SPV_IMAGE_OP_BIAS) {
        ops[n++] = io->bias;
    }
    if (io->mask & SPV_IMAGE_OP_LOD) {
        ops[n++] = io->lod;
    }
    if (io->mask & SPV_IMAGE_OP_GRAD) {
        ops[n++] = io->dx;
        ops[n++] = io->dy;
    }
    if (io->mask & (SPV_IMAGE_OP_CONST_OFFSET | SPV_IMAGE_OP_OFFSET | SPV_IMAGE_OP_CONST_OFFSETS)) {
        ops[n++] = io->offset;
    }
    if (io->mask & SPV_IMAGE_OP_SAMPLE) {
        ops[n++] = io->sample;
    }
    return n;
}

static bool is_const_inst(lw_t* l, uint32_t id) {
    const spv_inst_t* d = spv_def(l->m, id);
    return d && (((d->op >= SPV_OP_CONSTANT_TRUE) && (d->op <= SPV_OP_CONSTANT_NULL)) ||
                 ((d->op >= SPV_OP_SPEC_CONSTANT_TRUE) && (d->op <= SPV_OP_SPEC_CONSTANT_COMPOSITE)));
}

static void set_offset(lw_t* l, imgops_t* io, ast_node_t* arg, uint32_t v) {
    io->offset = v;
    if (arg->ty->kind == TYPE_ARRAY) {
        io->mask |= SPV_IMAGE_OP_CONST_OFFSETS;
        spv_capability(l->m, SPV_CAP_IMAGE_GATHER_EXTENDED);
    } else if (is_const_inst(l, v)) {
        io->mask |= SPV_IMAGE_OP_CONST_OFFSET;
    } else {
        io->mask |= SPV_IMAGE_OP_OFFSET;
        spv_capability(l->m, SPV_CAP_IMAGE_GATHER_EXTENDED);
    }
}

// coordinate of a projective lookup: (coords, q), q from the last component
static uint32_t proj_coord(lw_t* l, const type_t* st, ast_node_t* p, uint32_t pv) {
    int nc = (st->dim == DIM_1D) ? 1 : (st->dim == DIM_3D) ? 3 : 2;
    int pn = p->ty->count;
    if (pn == nc + 1) {
        return pv;
    }
    uint32_t ops[6] = { pv, pv };
    for (int i = 0; i < nc; i++) {
        ops[2 + i] = (uint32_t)i;
    }
    ops[2 + nc] = (uint32_t)(pn - 1);
    return emit(l, SPV_OP_VECTOR_SHUFFLE, ty(l, types_vector(l->ts, TYPE_FLOAT, nc + 1)), ops, 3 + nc);
}

static uint32_t texture_call(lw_t* l, ast_node_t* n, builtin_fn_t fn) {
    ast_node_t** args = n->list.items;
    int na = n->list.len;
    const type_t* st = args[0]->ty;
    SKCC_ASSERT(na <= MAX_ARGS);
    uint32_t v[MAX_ARGS] = { 0 };
    for (int i = 1; i < na; i++) {
        v[i] = expr(l, args[i]);
    }
    v[0] = expr(l, args[0]);    // sampled image last: same block as its use
    uint32_t rt = ty(l, n->ty);
    uint32_t ft = ty(l, types_scalar(l->ts, TYPE_FLOAT));
    bool fs = (l->s->stage == STAGE_FS);
    bool shadow = st->shadow;
    bool cube_array_shadow = shadow && (st->dim == DIM_CUBE) && st->arrayed;
    imgops_t io;
    memset(&io, 0, sizeof(io));
    uint32_t image = 0;
    if ((fn == BI_TEXELFETCH) || (fn == BI_TEXELFETCHOFFSET) || (fn == BI_TEXTURESIZE) || (fn == BI_TEXTUREQUERYLEVELS) ||
        (fn == BI_TEXTURESAMPLES)) {
        // the image type inside the sampled image type of the value
        uint32_t sit = spv_def(l->m, v[0])->type;
        image = emit(l, SPV_OP_IMAGE, spv_def(l->m, sit)->ops[0], OPS(v[0]));
    }
    if ((fn == BI_TEXTURESIZE) || (fn == BI_TEXTUREQUERYLEVELS) || (fn == BI_TEXTURESAMPLES) || (fn == BI_TEXTUREQUERYLOD)) {
        spv_capability(l->m, SPV_CAP_IMAGE_QUERY);
    }
    switch (fn) {
        case BI_TEXTURESIZE:
            if (na == 2) {
                return emit(l, SPV_OP_IMAGE_QUERY_SIZE_LOD, rt, OPS(image, v[1]));
            }
            return emit(l, SPV_OP_IMAGE_QUERY_SIZE, rt, OPS(image));
        case BI_TEXTUREQUERYLEVELS:
            return emit(l, SPV_OP_IMAGE_QUERY_LEVELS, rt, OPS(image));
        case BI_TEXTURESAMPLES:
            return emit(l, SPV_OP_IMAGE_QUERY_SAMPLES, rt, OPS(image));
        case BI_TEXTUREQUERYLOD:
            return emit(l, SPV_OP_IMAGE_QUERY_LOD, rt, OPS(v[0], v[1]));
        case BI_TEXELFETCH:
        case BI_TEXELFETCHOFFSET: {
            int k = 2;
            if (st->ms) {
                io.mask |= SPV_IMAGE_OP_SAMPLE;
                io.sample = v[k++];
            } else if ((st->dim != DIM_BUFFER) && (st->dim != DIM_RECT)) {
                io.mask |= SPV_IMAGE_OP_LOD;
                io.lod = v[k++];
            }
            if (fn == BI_TEXELFETCHOFFSET) {
                set_offset(l, &io, args[k], v[k]);
            }
            uint32_t ops[12] = { image, v[1] };
            return emit(l, SPV_OP_IMAGE_FETCH, rt, ops, put_imgops(&io, ops, 2));
        }
        case BI_TEXTUREGATHER:
        case BI_TEXTUREGATHEROFFSET:
        case BI_TEXTUREGATHEROFFSETS: {
            int k = 2;
            uint32_t third = 0;
            if (shadow) {
                third = v[k++];
            }
            if (fn != BI_TEXTUREGATHER) {
                set_offset(l, &io, args[k], v[k]);
                k++;
            }
            if (!shadow) {
                third = (k < na) ? v[k] : spv_const_int(l->m, 0);
            }
            uint32_t ops[12] = { v[0], v[1], third };
            return emit(l, shadow ? SPV_OP_IMAGE_DREF_GATHER : SPV_OP_IMAGE_GATHER, rt, ops, put_imgops(&io, ops, 3));
        }
        default:
            break;
    }
    // sampling functions
    bool proj = (fn == BI_TEXTUREPROJ) || (fn == BI_TEXTUREPROJOFFSET) || (fn == BI_TEXTUREPROJLOD) ||
                (fn == BI_TEXTUREPROJLODOFFSET) || (fn == BI_TEXTUREPROJGRAD) || (fn == BI_TEXTUREPROJGRADOFFSET);
    bool lod = (fn == BI_TEXTURELOD) || (fn == BI_TEXTURELODOFFSET) || (fn == BI_TEXTUREPROJLOD) || (fn == BI_TEXTUREPROJLODOFFSET);
    bool grad = (fn == BI_TEXTUREGRAD) || (fn == BI_TEXTUREGRADOFFSET) || (fn == BI_TEXTUREPROJGRAD) || (fn == BI_TEXTUREPROJGRADOFFSET);
    bool offset = (fn == BI_TEXTUREOFFSET) || (fn == BI_TEXTUREPROJOFFSET) || (fn == BI_TEXTURELODOFFSET) ||
                  (fn == BI_TEXTUREPROJLODOFFSET) || (fn == BI_TEXTUREGRADOFFSET) || (fn == BI_TEXTUREPROJGRADOFFSET);
    uint32_t coord = proj ? proj_coord(l, st, args[1], v[1]) : v[1];
    uint32_t dref = 0;
    int k = 2;
    if (shadow) {
        if (cube_array_shadow) {
            dref = v[k++];
        } else {
            int pn = args[1]->ty->count;
            dref = extract(l, ft, v[1], proj ? 2 : pn - 1);
        }
    }
    if (lod) {
        io.mask |= SPV_IMAGE_OP_LOD;
        io.lod = v[k++];
    }
    if (grad) {
        io.mask |= SPV_IMAGE_OP_GRAD;
        io.dx = v[k++];
        io.dy = v[k++];
    }
    if (offset) {
        set_offset(l, &io, args[k], v[k]);
        k++;
    }
    bool explicit_lod = lod || grad;
    if (k < na) {
        io.mask |= SPV_IMAGE_OP_BIAS;
        io.bias = v[k++];
    }
    if (!explicit_lod && !fs) {
        // implicit lod only exists in fragment shaders: use lod 0
        explicit_lod = true;
        io.mask |= SPV_IMAGE_OP_LOD;
        io.lod = spv_const_float(l->m, 0.0f);
    }
    uint16_t op = 0;
    if (proj) {
        op = shadow ? (explicit_lod ? SPV_OP_IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD : SPV_OP_IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD)
                    : (explicit_lod ? SPV_OP_IMAGE_SAMPLE_PROJ_EXPLICIT_LOD : SPV_OP_IMAGE_SAMPLE_PROJ_IMPLICIT_LOD);
    } else {
        op = shadow ? (explicit_lod ? SPV_OP_IMAGE_SAMPLE_DREF_EXPLICIT_LOD : SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD)
                    : (explicit_lod ? SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD : SPV_OP_IMAGE_SAMPLE_IMPLICIT_LOD);
    }
    uint32_t ops[12] = { v[0], coord };
    int no = 2;
    if (shadow) {
        ops[no++] = dref;
    }
    return emit(l, op, rt, ops, put_imgops(&io, ops, no));
}

static uint32_t atomic_scope_ops(lw_t* l, uint32_t* ops) {
    ops[0] = spv_const_uint(l->m, SPV_SCOPE_DEVICE);
    ops[1] = spv_const_uint(l->m, 0);
    return 2;
}

static uint16_t atomic_op(builtin_fn_t fn, type_kind_t k) {
    switch (fn) {
        case BI_ATOMICADD: case BI_IMAGEATOMICADD: return SPV_OP_ATOMIC_I_ADD;
        case BI_ATOMICMIN: case BI_IMAGEATOMICMIN: return (k == TYPE_INT) ? SPV_OP_ATOMIC_S_MIN : SPV_OP_ATOMIC_U_MIN;
        case BI_ATOMICMAX: case BI_IMAGEATOMICMAX: return (k == TYPE_INT) ? SPV_OP_ATOMIC_S_MAX : SPV_OP_ATOMIC_U_MAX;
        case BI_ATOMICAND: case BI_IMAGEATOMICAND: return SPV_OP_ATOMIC_AND;
        case BI_ATOMICOR: case BI_IMAGEATOMICOR: return SPV_OP_ATOMIC_OR;
        case BI_ATOMICXOR: case BI_IMAGEATOMICXOR: return SPV_OP_ATOMIC_XOR;
        case BI_ATOMICEXCHANGE: case BI_IMAGEATOMICEXCHANGE: return SPV_OP_ATOMIC_EXCHANGE;
        default: return SPV_OP_ATOMIC_COMPARE_EXCHANGE;
    }
}

// atomic operation on a pointer, data args start at args[k]
static uint32_t atomic_ops(lw_t* l, ast_node_t* n, builtin_fn_t fn, uint32_t ptr, int k) {
    uint32_t rt = ty(l, n->ty);
    uint16_t op = atomic_op(fn, types_base(n->ty));
    uint32_t ops[7] = { ptr };
    int no = 1 + atomic_scope_ops(l, ops + 1);
    if (op == SPV_OP_ATOMIC_COMPARE_EXCHANGE) {
        uint32_t cmp = expr(l, n->list.items[k]);
        uint32_t val = expr(l, n->list.items[k + 1]);
        ops[no++] = spv_const_uint(l->m, 0);
        ops[no++] = val;
        ops[no++] = cmp;
    } else {
        ops[no++] = expr(l, n->list.items[k]);
    }
    return emit(l, op, rt, ops, no);
}

static uint32_t image_call(lw_t* l, ast_node_t* n, builtin_fn_t fn) {
    ast_node_t** args = n->list.items;
    int na = n->list.len;
    const type_t* it = args[0]->ty;
    uint32_t rt = ty(l, n->ty);
    bool atomic = (fn >= BI_IMAGEATOMICADD) && (fn <= BI_IMAGEATOMICCOMPSWAP);
    if (atomic) {
        lval_t lv;
        uint32_t ptr = arg_ptr(l, args[0], &lv);
        if (!ptr) {
            return 0;
        }
        uint32_t coord = expr(l, args[1]);
        uint32_t sample = it->ms ? expr(l, args[2]) : spv_const_uint(l->m, 0);
        uint32_t pt = ptr_type(l, SPV_SC_IMAGE, ty(l, n->ty));
        uint32_t tp = emit(l, SPV_OP_IMAGE_TEXEL_POINTER, pt, OPS(ptr, coord, sample));
        return atomic_ops(l, n, fn, tp, it->ms ? 3 : 2);
    }
    SKCC_ASSERT(na <= MAX_ARGS);
    uint32_t v[MAX_ARGS] = { 0 };
    for (int i = 1; i < na; i++) {
        v[i] = expr(l, args[i]);
    }
    v[0] = expr(l, args[0]);
    // format operand of the OpTypeImage
    bool unknown = (spv_def(l->m, spv_def(l->m, v[0])->type)->ops[6] == 0);
    imgops_t io;
    memset(&io, 0, sizeof(io));
    switch (fn) {
        case BI_IMAGESIZE:
            spv_capability(l->m, SPV_CAP_IMAGE_QUERY);
            return emit(l, SPV_OP_IMAGE_QUERY_SIZE, rt, OPS(v[0]));
        case BI_IMAGESAMPLES:
            spv_capability(l->m, SPV_CAP_IMAGE_QUERY);
            return emit(l, SPV_OP_IMAGE_QUERY_SAMPLES, rt, OPS(v[0]));
        case BI_IMAGELOAD: {
            if (unknown && (it->kind == TYPE_IMAGE)) {
                spv_capability(l->m, SPV_CAP_STORAGE_IMAGE_READ_WITHOUT_FORMAT);
            }
            if (it->ms) {
                io.mask |= SPV_IMAGE_OP_SAMPLE;
                io.sample = v[2];
            }
            uint32_t ops[8] = { v[0], v[1] };
            return emit(l, SPV_OP_IMAGE_READ, rt, ops, put_imgops(&io, ops, 2));
        }
        case BI_IMAGESTORE: {
            if (unknown) {
                spv_capability(l->m, SPV_CAP_STORAGE_IMAGE_WRITE_WITHOUT_FORMAT);
            }
            if (it->ms) {
                io.mask |= SPV_IMAGE_OP_SAMPLE;
                io.sample = v[2];
            }
            uint32_t ops[8] = { v[0], v[1], v[it->ms ? 3 : 2] };
            emit0(l, SPV_OP_IMAGE_WRITE, ops, put_imgops(&io, ops, 3));
            return 0;
        }
        case BI_SUBPASSLOAD: {
            uint32_t zero = spv_const_int(l->m, 0);
            uint32_t coord = spv_constant(l->m, SPV_OP_CONSTANT_COMPOSITE, ty(l, types_vector(l->ts, TYPE_INT, 2)), OPS(zero, zero));
            if (it->ms) {
                io.mask |= SPV_IMAGE_OP_SAMPLE;
                io.sample = v[1];
            }
            uint32_t ops[8] = { v[0], coord };
            return emit(l, SPV_OP_IMAGE_READ, rt, ops, put_imgops(&io, ops, 2));
        }
        default:
            SKCC_UNREACHABLE();
            return 0;
    }
}

static const struct {
    builtin_fn_t fn;
    uint16_t f, s, u;
} ext_map[] = {
    { BI_RADIANS, SPV_GLSL_RADIANS, 0, 0 }, { BI_DEGREES, SPV_GLSL_DEGREES, 0, 0 }, { BI_SIN, SPV_GLSL_SIN, 0, 0 },
    { BI_COS, SPV_GLSL_COS, 0, 0 }, { BI_TAN, SPV_GLSL_TAN, 0, 0 }, { BI_ASIN, SPV_GLSL_ASIN, 0, 0 },
    { BI_ACOS, SPV_GLSL_ACOS, 0, 0 }, { BI_SINH, SPV_GLSL_SINH, 0, 0 }, { BI_COSH, SPV_GLSL_COSH, 0, 0 },
    { BI_TANH, SPV_GLSL_TANH, 0, 0 }, { BI_ASINH, SPV_GLSL_ASINH, 0, 0 }, { BI_ACOSH, SPV_GLSL_ACOSH, 0, 0 },
    { BI_ATANH, SPV_GLSL_ATANH, 0, 0 }, { BI_POW, SPV_GLSL_POW, 0, 0 }, { BI_EXP, SPV_GLSL_EXP, 0, 0 },
    { BI_LOG, SPV_GLSL_LOG, 0, 0 }, { BI_EXP2, SPV_GLSL_EXP2, 0, 0 }, { BI_LOG2, SPV_GLSL_LOG2, 0, 0 },
    { BI_SQRT, SPV_GLSL_SQRT, 0, 0 }, { BI_INVERSESQRT, SPV_GLSL_INVERSE_SQRT, 0, 0 },
    { BI_ABS, SPV_GLSL_F_ABS, SPV_GLSL_S_ABS, SPV_GLSL_S_ABS }, { BI_SIGN, SPV_GLSL_F_SIGN, SPV_GLSL_S_SIGN, SPV_GLSL_S_SIGN },
    { BI_FLOOR, SPV_GLSL_FLOOR, 0, 0 }, { BI_TRUNC, SPV_GLSL_TRUNC, 0, 0 }, { BI_ROUND, SPV_GLSL_ROUND, 0, 0 },
    { BI_ROUNDEVEN, SPV_GLSL_ROUND_EVEN, 0, 0 }, { BI_CEIL, SPV_GLSL_CEIL, 0, 0 }, { BI_FRACT, SPV_GLSL_FRACT, 0, 0 },
    { BI_MIN, SPV_GLSL_F_MIN, SPV_GLSL_S_MIN, SPV_GLSL_U_MIN }, { BI_MAX, SPV_GLSL_F_MAX, SPV_GLSL_S_MAX, SPV_GLSL_U_MAX },
    { BI_CLAMP, SPV_GLSL_F_CLAMP, SPV_GLSL_S_CLAMP, SPV_GLSL_U_CLAMP }, { BI_STEP, SPV_GLSL_STEP, 0, 0 },
    { BI_SMOOTHSTEP, SPV_GLSL_SMOOTH_STEP, 0, 0 }, { BI_FMA, SPV_GLSL_FMA, 0, 0 }, { BI_LDEXP, SPV_GLSL_LDEXP, 0, 0 },
    { BI_PACKUNORM2X16, SPV_GLSL_PACK_UNORM_2X16, 0, 0 }, { BI_PACKSNORM2X16, SPV_GLSL_PACK_SNORM_2X16, 0, 0 },
    { BI_PACKUNORM4X8, SPV_GLSL_PACK_UNORM_4X8, 0, 0 }, { BI_PACKSNORM4X8, SPV_GLSL_PACK_SNORM_4X8, 0, 0 },
    { BI_UNPACKUNORM2X16, SPV_GLSL_UNPACK_UNORM_2X16, 0, 0 }, { BI_UNPACKSNORM2X16, SPV_GLSL_UNPACK_SNORM_2X16, 0, 0 },
    { BI_UNPACKUNORM4X8, SPV_GLSL_UNPACK_UNORM_4X8, 0, 0 }, { BI_UNPACKSNORM4X8, SPV_GLSL_UNPACK_SNORM_4X8, 0, 0 },
    { BI_PACKHALF2X16, SPV_GLSL_PACK_HALF_2X16, 0, 0 }, { BI_UNPACKHALF2X16, SPV_GLSL_UNPACK_HALF_2X16, 0, 0 },
    { BI_PACKDOUBLE2X32, SPV_GLSL_PACK_DOUBLE_2X32, 0, 0 }, { BI_UNPACKDOUBLE2X32, SPV_GLSL_UNPACK_DOUBLE_2X32, 0, 0 },
    { BI_LENGTH, SPV_GLSL_LENGTH, 0, 0 }, { BI_DISTANCE, SPV_GLSL_DISTANCE, 0, 0 }, { BI_CROSS, SPV_GLSL_CROSS, 0, 0 },
    { BI_NORMALIZE, SPV_GLSL_NORMALIZE, 0, 0 }, { BI_FACEFORWARD, SPV_GLSL_FACE_FORWARD, 0, 0 },
    { BI_REFLECT, SPV_GLSL_REFLECT, 0, 0 }, { BI_REFRACT, SPV_GLSL_REFRACT, 0, 0 },
    { BI_DETERMINANT, SPV_GLSL_DETERMINANT, 0, 0 }, { BI_INVERSE, SPV_GLSL_MATRIX_INVERSE, 0, 0 },
    { BI_FINDLSB, SPV_GLSL_FIND_I_LSB, SPV_GLSL_FIND_I_LSB, SPV_GLSL_FIND_I_LSB },
    { BI_FINDMSB, 0, SPV_GLSL_FIND_S_MSB, SPV_GLSL_FIND_U_MSB },
};

static const struct {
    builtin_fn_t fn;
    uint16_t op;
} core_map[] = {
    { BI_ISNAN, SPV_OP_IS_NAN }, { BI_ISINF, SPV_OP_IS_INF }, { BI_FLOATBITSTOINT, SPV_OP_BITCAST },
    { BI_FLOATBITSTOUINT, SPV_OP_BITCAST }, { BI_INTBITSTOFLOAT, SPV_OP_BITCAST }, { BI_UINTBITSTOFLOAT, SPV_OP_BITCAST },
    { BI_TRANSPOSE, SPV_OP_TRANSPOSE }, { BI_OUTERPRODUCT, SPV_OP_OUTER_PRODUCT }, { BI_ANY, SPV_OP_ANY },
    { BI_ALL, SPV_OP_ALL }, { BI_NOT, SPV_OP_LOGICAL_NOT }, { BI_BITFIELDINSERT, SPV_OP_BIT_FIELD_INSERT },
    { BI_BITFIELDREVERSE, SPV_OP_BIT_REVERSE }, { BI_BITCOUNT, SPV_OP_BIT_COUNT }, { BI_DFDX, SPV_OP_DPDX },
    { BI_DFDY, SPV_OP_DPDY }, { BI_FWIDTH, SPV_OP_FWIDTH }, { BI_DFDXFINE, SPV_OP_DPDX_FINE },
    { BI_DFDYFINE, SPV_OP_DPDY_FINE }, { BI_FWIDTHFINE, SPV_OP_FWIDTH_FINE }, { BI_DFDXCOARSE, SPV_OP_DPDX_COARSE },
    { BI_DFDYCOARSE, SPV_OP_DPDY_COARSE }, { BI_FWIDTHCOARSE, SPV_OP_FWIDTH_COARSE },
};

static uint32_t builtin_call(lw_t* l, ast_node_t* n) {
    builtin_fn_t fn = n->bsig->fn;
    ast_node_t** args = n->list.items;
    int na = n->list.len;
    const type_t* rt = n->ty;
    if (((fn >= BI_TEXTURESIZE) && (fn <= BI_TEXTUREGATHEROFFSETS))) {
        return texture_call(l, n, fn);
    }
    if (((fn >= BI_IMAGESIZE) && (fn <= BI_IMAGEATOMICCOMPSWAP)) || (fn == BI_SUBPASSLOAD)) {
        return image_call(l, n, fn);
    }
    if ((fn >= BI_ATOMICADD) && (fn <= BI_ATOMICCOMPSWAP)) {
        lval_t lv;
        uint32_t ptr = arg_ptr(l, args[0], &lv);
        return ptr ? atomic_ops(l, n, fn, ptr, 1) : 0;
    }
    if ((fn >= BI_INTERPOLATEATCENTROID) && (fn <= BI_INTERPOLATEATOFFSET)) {
        spv_capability(l->m, SPV_CAP_INTERPOLATION_FUNCTION);
        lval_t lv;
        uint32_t ptr = arg_ptr(l, args[0], &lv);
        if (!ptr) {
            return 0;
        }
        static const spv_glsl_t insts[3] = { SPV_GLSL_INTERPOLATE_AT_CENTROID, SPV_GLSL_INTERPOLATE_AT_SAMPLE, SPV_GLSL_INTERPOLATE_AT_OFFSET };
        uint32_t ops[2] = { ptr, (na > 1) ? expr(l, args[1]) : 0 };
        uint32_t r = ext(l, ty(l, lv.t), insts[fn - BI_INTERPOLATEATCENTROID], ops, na);
        return (lv.swz_len > 0) ? swizzle_value(l, r, lv.t, lv.swz, lv.swz_len) : r;
    }
    switch (fn) {
        case BI_BARRIER:
            emit0(l, SPV_OP_CONTROL_BARRIER, OPS(spv_const_uint(l->m, SPV_SCOPE_WORKGROUP), spv_const_uint(l->m, SPV_SCOPE_WORKGROUP),
                spv_const_uint(l->m, SPV_SEM_ACQUIRE_RELEASE | SPV_SEM_WORKGROUP_MEMORY)));
            return 0;
        case BI_MEMORYBARRIER:
        case BI_MEMORYBARRIERBUFFER:
        case BI_MEMORYBARRIERSHARED:
        case BI_MEMORYBARRIERIMAGE:
        case BI_GROUPMEMORYBARRIER: {
            uint32_t all = SPV_SEM_ACQUIRE_RELEASE | SPV_SEM_UNIFORM_MEMORY | SPV_SEM_WORKGROUP_MEMORY | SPV_SEM_ATOMIC_COUNTER_MEMORY | SPV_SEM_IMAGE_MEMORY;
            uint32_t sem = (fn == BI_MEMORYBARRIERBUFFER) ? (SPV_SEM_ACQUIRE_RELEASE | SPV_SEM_UNIFORM_MEMORY)
                         : (fn == BI_MEMORYBARRIERSHARED) ? (SPV_SEM_ACQUIRE_RELEASE | SPV_SEM_WORKGROUP_MEMORY)
                         : (fn == BI_MEMORYBARRIERIMAGE) ? (SPV_SEM_ACQUIRE_RELEASE | SPV_SEM_IMAGE_MEMORY) : all;
            uint32_t scope = (fn == BI_GROUPMEMORYBARRIER) ? SPV_SCOPE_WORKGROUP : SPV_SCOPE_DEVICE;
            emit0(l, SPV_OP_MEMORY_BARRIER, OPS(spv_const_uint(l->m, scope), spv_const_uint(l->m, sem)));
            return 0;
        }
        default:
            break;
    }
    // value arguments (out arguments are stored after the call)
    uint32_t v[MAX_ARGS];
    for (int i = 0; i < na; i++) {
        bool out = (n->bsig->flags[i] & (BPARAM_OUT | BPARAM_INOUT)) != 0;
        v[i] = out ? 0 : expr(l, args[i]);
    }
    type_kind_t k = (na > 0) ? types_base(args[0]->ty) : TYPE_FLOAT;
    uint32_t r = ty(l, rt);
    if ((fn == BI_DFDXFINE) || (fn == BI_DFDYFINE) || (fn == BI_FWIDTHFINE) || (fn == BI_DFDXCOARSE) || (fn == BI_DFDYCOARSE) ||
        (fn == BI_FWIDTHCOARSE)) {
        spv_capability(l->m, SPV_CAP_DERIVATIVE_CONTROL);
    }
    for (int i = 0; i < SKCC_COUNTOF(core_map); i++) {
        if (core_map[i].fn == fn) {
            return emit(l, core_map[i].op, r, v, na);
        }
    }
    switch (fn) {
        case BI_MIN:
        case BI_MAX:
        case BI_CLAMP:
        case BI_STEP:
        case BI_SMOOTHSTEP:
            for (int i = 0; i < na; i++) {
                v[i] = splat_to(l, rt, args[i]->ty, v[i]);
            }
            break;
        case BI_ATAN:
            return ext(l, r, (na == 2) ? SPV_GLSL_ATAN2 : SPV_GLSL_ATAN, v, na);
        case BI_MOD:
            return emit(l, SPV_OP_F_MOD, r, OPS(v[0], splat_to(l, rt, args[1]->ty, v[1])));
        case BI_MIX:
            if (types_base(args[2]->ty) == TYPE_BOOL) {
                return emit(l, SPV_OP_SELECT, r, OPS(v[2], v[1], v[0]));
            }
            return ext(l, r, SPV_GLSL_F_MIX, OPS(v[0], v[1], splat_to(l, rt, args[2]->ty, v[2])));
        case BI_DOT:
            if (types_is_scalar(args[0]->ty)) {
                return emit(l, SPV_OP_F_MUL, r, OPS(v[0], v[1]));
            }
            return emit(l, SPV_OP_DOT, r, OPS(v[0], v[1]));
        case BI_MATRIXCOMPMULT: {
            uint32_t cols[4];
            uint32_t ct = ty(l, rt->elem);
            for (int c = 0; c < rt->count; c++) {
                cols[c] = emit(l, SPV_OP_F_MUL, ct, OPS(extract(l, ct, v[0], c), extract(l, ct, v[1], c)));
            }
            return construct(l, r, cols, rt->count);
        }
        case BI_MODF:
        case BI_FREXP: {
            const type_t* ot = args[1]->ty;
            uint32_t st = spv_type(l->m, SPV_OP_TYPE_STRUCT, OPS(r, ty(l, ot)));
            uint32_t s = ext(l, st, (fn == BI_MODF) ? SPV_GLSL_MODF_STRUCT : SPV_GLSL_FREXP_STRUCT, v, 1);
            store_out(l, args[1], extract(l, ty(l, ot), s, 1), ot);
            return extract(l, r, s, 0);
        }
        case BI_UADDCARRY:
        case BI_USUBBORROW: {
            uint32_t st = spv_type(l->m, SPV_OP_TYPE_STRUCT, OPS(r, r));
            uint32_t s = emit(l, (fn == BI_UADDCARRY) ? SPV_OP_I_ADD_CARRY : SPV_OP_I_SUB_BORROW, st, OPS(v[0], v[1]));
            store_out(l, args[2], extract(l, r, s, 1), rt);
            return extract(l, r, s, 0);
        }
        case BI_UMULEXTENDED:
        case BI_IMULEXTENDED: {
            const type_t* at = args[0]->ty;
            uint32_t et = ty(l, at);
            uint32_t st = spv_type(l->m, SPV_OP_TYPE_STRUCT, OPS(et, et));
            uint32_t s = emit(l, (fn == BI_UMULEXTENDED) ? SPV_OP_U_MUL_EXTENDED : SPV_OP_S_MUL_EXTENDED, st, OPS(v[0], v[1]));
            store_out(l, args[2], extract(l, et, s, 1), at);
            store_out(l, args[3], extract(l, et, s, 0), at);
            return 0;
        }
        case BI_BITFIELDEXTRACT:
            return emit(l, (k == TYPE_INT) ? SPV_OP_BIT_FIELD_S_EXTRACT : SPV_OP_BIT_FIELD_U_EXTRACT, r, v, na);
        case BI_LESSTHAN:
            return binop(l, TOK_LT, rt, args[0]->ty, v[0], args[1]->ty, v[1]);
        case BI_LESSTHANEQUAL:
            return binop(l, TOK_LE, rt, args[0]->ty, v[0], args[1]->ty, v[1]);
        case BI_GREATERTHAN:
            return binop(l, TOK_GT, rt, args[0]->ty, v[0], args[1]->ty, v[1]);
        case BI_GREATERTHANEQUAL:
            return binop(l, TOK_GE, rt, args[0]->ty, v[0], args[1]->ty, v[1]);
        case BI_EQUAL:
        case BI_NOTEQUAL: {
            bool ne = (fn == BI_NOTEQUAL);
            uint16_t op = ((k == TYPE_FLOAT) || (k == TYPE_DOUBLE)) ? (ne ? SPV_OP_F_UNORD_NOT_EQUAL : SPV_OP_F_ORD_EQUAL)
                        : (k == TYPE_BOOL) ? (ne ? SPV_OP_LOGICAL_NOT_EQUAL : SPV_OP_LOGICAL_EQUAL)
                        : (ne ? SPV_OP_I_NOT_EQUAL : SPV_OP_I_EQUAL);
            return emit(l, op, r, OPS(v[0], v[1]));
        }
        default:
            break;
    }
    for (int i = 0; i < SKCC_COUNTOF(ext_map); i++) {
        if (ext_map[i].fn == fn) {
            uint16_t inst = ((k == TYPE_FLOAT) || (k == TYPE_DOUBLE)) ? ext_map[i].f : (k == TYPE_INT) ? ext_map[i].s : ext_map[i].u;
            if (inst == 0) {
                inst = ext_map[i].f;
            }
            return ext(l, r, (spv_glsl_t)inst, v, na);
        }
    }
    error(l, n->loc, "built-in function '%s' is not supported", builtins_fn_name(fn));
    return 0;
}

static uint32_t method(lw_t* l, ast_node_t* n) {
    // length() of a run-time array: OpArrayLength on the block
    lval_t lv;
    if (!lval(l, n->a, &lv) || lv.is_value || (lv.last_member < 0)) {
        error(l, n->loc, "%s", "length() of this array is not supported");
        return 0;
    }
    lval_t st = lv;
    st.num_idx--;
    st.t = 0;
    uint32_t sptr = 0;
    if (st.num_idx == 0) {
        sptr = st.base;
    } else {
        // the struct type: walk the block type along the indices
        sym_t* root = 0;
        for (ast_node_t* a = n->a; a; a = a->a) {
            if (a->kind == AST_IDENT) {
                root = a->sym;
                break;
            }
        }
        SKCC_ASSERT(root);
        const type_t* bt = root->block ? root->block->type : root->type;
        while (bt->kind == TYPE_ARRAY) {
            bt = bt->elem;
        }
        st.t = bt;
        st.rm = false;
        sptr = lval_ptr(l, &st);
    }
    uint32_t len = emit(l, SPV_OP_ARRAY_LENGTH, ty(l, types_scalar(l->ts, TYPE_UINT)), OPS(sptr, (uint32_t)lv.last_member));
    return emit(l, SPV_OP_BITCAST, ty(l, n->ty), OPS(len));
}

static uint32_t expr(lw_t* l, ast_node_t* n) {
    if (n->cval && (n->constness == AST_CONST_FULL)) {
        return const_of(l, n->cval);
    }
    switch (n->kind) {
        case AST_IDENT: {
            sym_t* s = n->sym;
            if (s->storage == STORAGE_SPEC_CONST) {
                return var(l, s)->value;
            }
            if (s->builtin && (s->storage == STORAGE_CONST)) {
                return l->wg_size;
            }
            lval_t lv;
            if (!lval(l, n, &lv)) {
                SKCC_UNREACHABLE();
            }
            return lval_load(l, &lv);
        }
        case AST_UNARY:
        case AST_POSTFIX:
            return unary(l, n);
        case AST_BINARY:
            if ((n->op == TOK_AND) || (n->op == TOK_OR)) {
                return logical(l, n);
            }
            return binop(l, n->op, n->ty, n->a->ty, expr(l, n->a), n->b->ty, expr(l, n->b));
        case AST_ASSIGN:
            return assign(l, n);
        case AST_TERNARY:
            return ternary(l, n);
        case AST_COMMA:
            expr(l, n->a);
            return expr(l, n->b);
        case AST_CALL:
            return n->bsig ? builtin_call(l, n) : user_call(l, n);
        case AST_CTOR:
            return ctor(l, n);
        case AST_INDEX:
        case AST_FIELD: {
            lval_t lv;
            if (!lval(l, n, &lv)) {
                SKCC_UNREACHABLE();
            }
            return lval_load(l, &lv);
        }
        case AST_METHOD:
            return method(l, n);
        case AST_CONVERT:
            return convert(l, expr(l, n->a), n->a->ty, n->ty);
        default:
            SKCC_UNREACHABLE();
            return 0;
    }
}

// --- statements ---

static void local_decl(lw_t* l, ast_node_t* d, bool init) {
    sym_t* s = d->sym;
    if (!s || !s->type) {
        return;
    }
    if ((s->constness == AST_CONST_FULL) && s->cval) {
        return;     // folded constant, every use is a constant
    }
    var_t* v = var(l, s);
    if (v->ptr == 0) {
        v->ptr = local_var(l, ty(l, s->type), s->name);
        v->sc = SPV_SC_FUNCTION;
    }
    if (init && d->a) {
        store(l, v->ptr, expr(l, d->a));
    }
}

static uint32_t cond_value(lw_t* l, ast_node_t* n) {
    if (n->kind == AST_VAR_DECL) {
        local_decl(l, n, true);
        return load(l, ty(l, n->sym->type), var(l, n->sym)->ptr);
    }
    return expr(l, n);
}

static void push_target(lw_t* l, uint32_t brk, uint32_t cont) {
    target_t t = { brk, cont };
    arr_push(l->a, &l->targets, t);
}

static void loop(lw_t* l, ast_node_t* cond, ast_node_t* incr, ast_node_t* body, bool is_do) {
    uint32_t header = new_label(l);
    uint32_t body_lbl = new_label(l);
    uint32_t cont = new_label(l);
    uint32_t merge = new_label(l);
    branch(l, header);
    begin(l, header);
    emit0(l, SPV_OP_LOOP_MERGE, OPS(merge, cont, 0));
    if (!is_do && cond) {
        uint32_t cond_lbl = new_label(l);
        branch(l, cond_lbl);
        begin(l, cond_lbl);
        branch_cond(l, cond_value(l, cond), body_lbl, merge);
    } else {
        branch(l, body_lbl);
    }
    begin(l, body_lbl);
    push_target(l, merge, cont);
    stmt(l, body);
    l->targets.len--;
    branch(l, cont);
    begin(l, cont);
    if (l->preds.items[cont] == 0) {
        branch(l, header);      // unreachable continue target
    } else if (is_do) {
        branch_cond(l, expr(l, cond), header, merge);
    } else {
        if (incr) {
            expr(l, incr);
        }
        branch(l, header);
    }
    begin_merge(l, merge);
}

static void switch_stmt(lw_t* l, ast_node_t* n) {
    uint32_t sel = expr(l, n->a);
    uint32_t merge = new_label(l);
    int num = n->list.len;
    uint32_t* labels = ARENA_NEW_N(l->a, uint32_t, SKCC_MAX(num, 1));
    uint32_t def = merge;
    ARR(uint32_t) ops = { 0 };
    arr_push(l->a, &ops, sel);
    arr_push(l->a, &ops, 0u);
    uint32_t cur = 0;
    for (int i = 0; i < num; i++) {
        ast_node_t* s = n->list.items[i];
        labels[i] = 0;
        if ((s->kind != AST_CASE) && (s->kind != AST_DEFAULT)) {
            cur = 0;
            continue;
        }
        if (cur == 0) {
            cur = new_label(l);
            labels[i] = cur;
        }
        if (s->kind == AST_DEFAULT) {
            def = cur;
        } else {
            arr_push(l->a, &ops, s->a->cval->v[0].u);
            arr_push(l->a, &ops, cur);
        }
    }
    ops.items[1] = def;
    emit0(l, SPV_OP_SELECTION_MERGE, OPS(merge, 0));
    emit0(l, SPV_OP_SWITCH, ops.items, ops.len);
    l->preds.items[def]++;
    for (int i = 3; i < ops.len; i += 2) {
        l->preds.items[ops.items[i]]++;
    }
    l->blk = 0;
    push_target(l, merge, 0);
    for (int i = 0; i < num; i++) {
        ast_node_t* s = n->list.items[i];
        if (labels[i]) {
            branch(l, labels[i]);   // fall through
            begin(l, labels[i]);
        } else if ((s->kind != AST_CASE) && (s->kind != AST_DEFAULT)) {
            stmt(l, s);
        }
    }
    l->targets.len--;
    branch(l, merge);
    begin_merge(l, merge);
}

static void stmt(lw_t* l, ast_node_t* n) {
    if (!n) {
        return;
    }
    if (!l->blk) {
        // unreachable code: only make the variables
        if (n->kind == AST_DECL_STMT) {
            for (int i = 0; i < n->list.len; i++) {
                if (n->list.items[i]->kind == AST_VAR_DECL) {
                    local_decl(l, n->list.items[i], false);
                }
            }
        }
        return;
    }
    switch (n->kind) {
        case AST_BLOCK:
            for (int i = 0; i < n->list.len; i++) {
                stmt(l, n->list.items[i]);
            }
            break;
        case AST_EXPR_STMT:
            expr(l, n->a);
            break;
        case AST_DECL_STMT:
            for (int i = 0; i < n->list.len; i++) {
                if (n->list.items[i]->kind == AST_VAR_DECL) {
                    local_decl(l, n->list.items[i], true);
                }
            }
            break;
        case AST_IF: {
            uint32_t c = expr(l, n->a);
            uint32_t merge = new_label(l);
            uint32_t lt = new_label(l);
            uint32_t lf = n->c ? new_label(l) : merge;
            emit0(l, SPV_OP_SELECTION_MERGE, OPS(merge, 0));
            branch_cond(l, c, lt, lf);
            begin(l, lt);
            stmt(l, n->b);
            branch(l, merge);
            if (n->c) {
                begin(l, lf);
                stmt(l, n->c);
                branch(l, merge);
            }
            begin_merge(l, merge);
            break;
        }
        case AST_FOR:
            stmt(l, n->a);
            if (l->blk) {
                loop(l, n->b, n->c, n->d, false);
            }
            break;
        case AST_WHILE:
            loop(l, n->a, 0, n->d, false);
            break;
        case AST_DO:
            loop(l, n->a, 0, n->d, true);
            break;
        case AST_SWITCH:
            switch_stmt(l, n);
            break;
        case AST_BREAK:
            branch(l, arr_last(&l->targets).brk);
            break;
        case AST_CONTINUE:
            for (int i = l->targets.len - 1; i >= 0; i--) {
                if (l->targets.items[i].cont) {
                    branch(l, l->targets.items[i].cont);
                    break;
                }
            }
            break;
        case AST_RETURN:
            if (n->a) {
                uint32_t v = expr(l, n->a);
                emit0(l, SPV_OP_RETURN_VALUE, OPS(v));
            } else {
                emit0(l, SPV_OP_RETURN, 0, 0);
            }
            l->blk = 0;
            break;
        case AST_DISCARD:
            emit0(l, SPV_OP_KILL, 0, 0);
            l->blk = 0;
            break;
        default:
            break;
    }
}

// --- globals ---

static bool ieq(str_t s, const char* lit) {
    int n = (int)strlen(lit);
    if (s.len != n) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        char c = s.ptr[i];
        if ((c >= 'A') && (c <= 'Z')) {
            c = (char)(c - 'A' + 'a');
        }
        if (c != lit[i]) {
            return false;
        }
    }
    return true;
}

static int layout_val(const ast_node_t* decl, const char* name, int def) {
    if (!decl) {
        return def;
    }
    for (int i = 0; i < decl->quals.layout.len; i++) {
        const ast_layout_t* e = &decl->quals.layout.items[i];
        if (ieq(e->name, name) && e->value && e->value->cval) {
            return e->value->cval->v[0].i;
        }
    }
    return def;
}


static uint32_t image_format(lw_t* l, const ast_node_t* decl) {
    if (!decl) {
        return 0;
    }
    for (int i = 0; i < decl->quals.layout.len; i++) {
        uint32_t fmt = spv_image_format_from_name(decl->quals.layout.items[i].name);
        if (fmt != 0) {
            if (spv_image_format_extended(fmt)) {
                spv_capability(l->m, SPV_CAP_STORAGE_IMAGE_EXTENDED_FORMATS);
            }
            return fmt;
        }
    }
    return 0;
}

static const struct {
    const char* name;
    spv_builtin_t builtin;
    int cap;
} builtin_vars[] = {
    { "gl_VertexIndex", SPV_BUILTIN_VERTEX_INDEX, -1 }, { "gl_InstanceIndex", SPV_BUILTIN_INSTANCE_INDEX, -1 },
    { "gl_Position", SPV_BUILTIN_POSITION, -1 }, { "gl_PointSize", SPV_BUILTIN_POINT_SIZE, -1 },
    { "gl_ClipDistance", SPV_BUILTIN_CLIP_DISTANCE, SPV_CAP_CLIP_DISTANCE },
    { "gl_CullDistance", SPV_BUILTIN_CULL_DISTANCE, SPV_CAP_CULL_DISTANCE },
    { "gl_FragCoord", SPV_BUILTIN_FRAG_COORD, -1 }, { "gl_FrontFacing", SPV_BUILTIN_FRONT_FACING, -1 },
    { "gl_PointCoord", SPV_BUILTIN_POINT_COORD, -1 }, { "gl_PrimitiveID", SPV_BUILTIN_PRIMITIVE_ID, SPV_CAP_GEOMETRY },
    { "gl_SampleID", SPV_BUILTIN_SAMPLE_ID, SPV_CAP_SAMPLE_RATE_SHADING },
    { "gl_SamplePosition", SPV_BUILTIN_SAMPLE_POSITION, SPV_CAP_SAMPLE_RATE_SHADING },
    { "gl_SampleMaskIn", SPV_BUILTIN_SAMPLE_MASK, -1 }, { "gl_Layer", SPV_BUILTIN_LAYER, SPV_CAP_GEOMETRY },
    { "gl_ViewportIndex", SPV_BUILTIN_VIEWPORT_INDEX, SPV_CAP_MULTI_VIEWPORT },
    { "gl_HelperInvocation", SPV_BUILTIN_HELPER_INVOCATION, -1 }, { "gl_FragDepth", SPV_BUILTIN_FRAG_DEPTH, -1 },
    { "gl_SampleMask", SPV_BUILTIN_SAMPLE_MASK, -1 }, { "gl_NumWorkGroups", SPV_BUILTIN_NUM_WORKGROUPS, -1 },
    { "gl_WorkGroupID", SPV_BUILTIN_WORKGROUP_ID, -1 }, { "gl_LocalInvocationID", SPV_BUILTIN_LOCAL_INVOCATION_ID, -1 },
    { "gl_GlobalInvocationID", SPV_BUILTIN_GLOBAL_INVOCATION_ID, -1 },
    { "gl_LocalInvocationIndex", SPV_BUILTIN_LOCAL_INVOCATION_INDEX, -1 },
};

// number of locations of an in/out type
static int loc_slots(const type_t* t) {
    switch (t->kind) {
        case TYPE_VECTOR:
            return ((t->elem->kind == TYPE_DOUBLE) && (t->count > 2)) ? 2 : 1;
        case TYPE_MATRIX:
            return t->count * loc_slots(t->elem);
        case TYPE_ARRAY:
            return t->count * loc_slots(t->elem);
        case TYPE_STRUCT: {
            int n = 0;
            for (int i = 0; i < t->num_members; i++) {
                n += loc_slots(t->members[i].type);
            }
            return n;
        }
        default:
            return 1;
    }
}

// io block with locations on its members (then all members have one)
static bool member_locations(const type_t* t) {
    for (int i = 0; t->is_block && (i < t->num_members); i++) {
        if (layout_val(t->members[i].decl, "location", -1) >= 0) {
            return true;
        }
    }
    return false;
}

static bool locs_free(const bool* used, int loc, int n) {
    for (int i = loc; i < loc + n; i++) {
        if ((i >= 256) || used[i]) {
            return false;
        }
    }
    return true;
}

static void mark_locs(bool* used, int loc, int n) {
    for (int i = loc; (i < loc + n) && (i < 256); i++) {
        if (i >= 0) {
            used[i] = true;
        }
    }
}

// explicit locations of all stage inputs and outputs, before automatic ones
static void collect_locations(lw_t* l) {
    for (int i = 0; i < l->s->globals.len; i++) {
        sym_t* s = l->s->globals.items[i];
        if (!s->type || s->builtin || s->block || ((s->storage != STORAGE_IN) && (s->storage != STORAGE_OUT))) {
            continue;
        }
        bool* used = l->used_loc[(s->storage == STORAGE_IN) ? 0 : 1];
        const type_t* bt = array_base(s->type);
        if (s->location >= 0) {
            mark_locs(used, s->location, loc_slots(s->type));
        } else if (member_locations(bt)) {
            for (int m = 0; m < bt->num_members; m++) {
                mark_locs(used, layout_val(bt->members[m].decl, "location", -1), loc_slots(bt->members[m].type));
            }
        }
    }
}

static void decorate_interp(lw_t* l, uint32_t id, int member, uint32_t q) {
    static const struct { uint32_t qual; spv_decoration_t deco; } map[] = {
        { QUAL_FLAT, SPV_DECO_FLAT }, { QUAL_NOPERSPECTIVE, SPV_DECO_NO_PERSPECTIVE }, { QUAL_CENTROID, SPV_DECO_CENTROID },
        { QUAL_SAMPLE, SPV_DECO_SAMPLE }, { QUAL_INVARIANT, SPV_DECO_INVARIANT },
    };
    for (int i = 0; i < SKCC_COUNTOF(map); i++) {
        if (q & map[i].qual) {
            if (map[i].qual == QUAL_SAMPLE) {
                spv_capability(l->m, SPV_CAP_SAMPLE_RATE_SHADING);
            }
            if (member < 0) {
                spv_decorate(l->m, id, map[i].deco, 0, 0);
            } else {
                spv_member_decorate(l->m, id, member, map[i].deco, 0, 0);
            }
        }
    }
}

static void decorate_memory(lw_t* l, uint32_t id, int member, uint32_t q) {
    static const struct { uint32_t qual; spv_decoration_t deco; } map[] = {
        { QUAL_READONLY, SPV_DECO_NON_WRITABLE }, { QUAL_WRITEONLY, SPV_DECO_NON_READABLE }, { QUAL_COHERENT, SPV_DECO_COHERENT },
        { QUAL_VOLATILE, SPV_DECO_VOLATILE }, { QUAL_RESTRICT, SPV_DECO_RESTRICT },
    };
    for (int i = 0; i < SKCC_COUNTOF(map); i++) {
        if (q & map[i].qual) {
            if (member < 0) {
                spv_decorate(l->m, id, map[i].deco, 0, 0);
            } else {
                spv_member_decorate(l->m, id, member, map[i].deco, 0, 0);
            }
        }
    }
}

static void builtin_var(lw_t* l, sym_t* s) {
    var_t* v = var(l, s);
    if (s->storage == STORAGE_CONST) {
        return;     // constants are folded, gl_WorkGroupSize see lower_run
    }
    spv_storage_class_t sc = (s->storage == STORAGE_IN) ? SPV_SC_INPUT : SPV_SC_OUTPUT;
    v->sc = sc;
    v->ptr = spv_global_var(l->m, ptr_type(l, sc, ty(l, s->type)), sc, 0);
    spv_name(l->m, v->ptr, s->name);
    for (int i = 0; i < SKCC_COUNTOF(builtin_vars); i++) {
        if (str_eq_cstr(s->name, builtin_vars[i].name)) {
            spv_decorate1(l->m, v->ptr, SPV_DECO_BUILT_IN, (uint32_t)builtin_vars[i].builtin);
            if (builtin_vars[i].cap >= 0) {
                spv_capability(l->m, (spv_capability_t)builtin_vars[i].cap);
            }
        }
    }
    if ((l->s->stage == STAGE_FS) && (sc == SPV_SC_INPUT) && types_contains_kind(s->type, TYPE_INT)) {
        spv_decorate(l->m, v->ptr, SPV_DECO_FLAT, 0, 0);
    }
    if (s->quals & QUAL_INVARIANT) {
        spv_decorate(l->m, v->ptr, SPV_DECO_INVARIANT, 0, 0);
    }
    arr_push(l->a, &l->iface, v->ptr);
}

static void io_var(lw_t* l, sym_t* s) {
    var_t* v = var(l, s);
    bool in = (s->storage == STORAGE_IN);
    spv_storage_class_t sc = in ? SPV_SC_INPUT : SPV_SC_OUTPUT;
    uint32_t t = ty(l, s->type);
    v->sc = sc;
    v->ptr = spv_global_var(l->m, ptr_type(l, sc, t), sc, 0);
    spv_name(l->m, v->ptr, shdc_name(l, s->name));
    const type_t* bt = array_base(s->type);
    if (!member_locations(bt)) {
        int loc = s->location;
        if (loc < 0) {
            // the first free range of locations (explicit locations are used)
            int n = loc_slots(s->type);
            bool* used = l->used_loc[in ? 0 : 1];
            loc = 0;
            while ((loc + n <= 256) && !locs_free(used, loc, n)) {
                loc++;
            }
            if (loc + n > 256) {
                error(l, s->loc, "no free location for '%s'", str_cstr(l->a, s->name));
                loc = 0;
            } else {
                mark_locs(used, loc, n);
            }
        }
        spv_decorate1(l->m, v->ptr, SPV_DECO_LOCATION, (uint32_t)loc);
    }
    int comp = layout_val(s->decl, "component", -1);
    if (comp >= 0) {
        spv_decorate1(l->m, v->ptr, SPV_DECO_COMPONENT, (uint32_t)comp);
    }
    int index = layout_val(s->decl, "index", -1);
    if (index >= 0) {
        spv_decorate1(l->m, v->ptr, SPV_DECO_INDEX, (uint32_t)index);
    }
    decorate_interp(l, v->ptr, -1, s->quals);
    if (bt->is_block) {
        uint32_t sid = ty(l, bt);
        spv_decorate(l->m, sid, SPV_DECO_BLOCK, 0, 0);
        for (int i = 0; i < bt->num_members; i++) {
            const ast_node_t* md = bt->members[i].decl;
            if (md) {
                decorate_interp(l, sid, i, md->quals.flags);
                int mloc = layout_val(md, "location", -1);
                if (mloc >= 0) {
                    spv_member_decorate(l->m, sid, i, SPV_DECO_LOCATION, OPS((uint32_t)mloc));
                }
                int mcomp = layout_val(md, "component", -1);
                if (mcomp >= 0) {
                    spv_member_decorate(l->m, sid, i, SPV_DECO_COMPONENT, OPS((uint32_t)mcomp));
                }
            }
        }
    }
    arr_push(l->a, &l->iface, v->ptr);
}

static void resource_var(lw_t* l, sym_t* s) {
    var_t* v = var(l, s);
    const type_t* bt = array_base(s->type);
    spv_module_t* m = l->m;
    if (bt->is_block) {
        bool push = (s->storage == STORAGE_PUSH_CONSTANT);
        bool buffer = (s->storage == STORAGE_BUFFER);
        v->rule = rule_of(bt->rule);
        v->sc = push ? SPV_SC_PUSH_CONSTANT : SPV_SC_UNIFORM;
        uint32_t t = ty_full(l, s->type, v->rule, false, 0);
        uint32_t sid = ty_full(l, bt, v->rule, false, 0);
        spv_decorate(m, sid, buffer ? SPV_DECO_BUFFER_BLOCK : SPV_DECO_BLOCK, 0, 0);
        if (buffer) {
            for (int i = 0; i < bt->num_members; i++) {
                const ast_node_t* md = bt->members[i].decl;
                decorate_memory(l, sid, i, s->quals | (md ? md->quals.flags : 0));
            }
        }
        v->ptr = spv_global_var(m, ptr_type(l, v->sc, t), v->sc, 0);
        spv_name(m, v->ptr, s->name);
        if (!push) {
            spv_decorate1(m, v->ptr, SPV_DECO_DESCRIPTOR_SET, (uint32_t)((s->set >= 0) ? s->set : (buffer ? 1 : 0)));
            spv_decorate1(m, v->ptr, SPV_DECO_BINDING, (uint32_t)((s->binding >= 0) ? s->binding : 0));
        }
        return;
    }
    v->format = (bt->kind == TYPE_IMAGE) ? image_format(l, s->decl) : 0;
    v->sc = SPV_SC_UNIFORM_CONSTANT;
    uint32_t t = ty_full(l, s->type, RULE_NONE, false, v->format);
    v->ptr = spv_global_var(m, ptr_type(l, v->sc, t), v->sc, 0);
    spv_name(m, v->ptr, s->name);
    spv_decorate1(m, v->ptr, SPV_DECO_DESCRIPTOR_SET, (uint32_t)((s->set >= 0) ? s->set : 1));
    spv_decorate1(m, v->ptr, SPV_DECO_BINDING, (uint32_t)((s->binding >= 0) ? s->binding : 0));
    if (bt->kind == TYPE_SUBPASS) {
        spv_decorate1(m, v->ptr, SPV_DECO_INPUT_ATTACHMENT_INDEX, (uint32_t)layout_val(s->decl, "input_attachment_index", 0));
    }
    if (bt->kind == TYPE_IMAGE) {
        decorate_memory(l, v->ptr, -1, s->quals);
    }
}

static void spec_const(lw_t* l, sym_t* s) {
    var_t* v = var(l, s);
    const type_t* t = s->type;
    uint32_t tid = ty(l, t);
    uint32_t id = spv_new_id(l->m);
    scalar_val_t d = s->cval->v[0];
    if (t->kind == TYPE_BOOL) {
        spv_add(l->m, SPV_SEC_GLOBALS, d.b ? SPV_OP_SPEC_CONSTANT_TRUE : SPV_OP_SPEC_CONSTANT_FALSE, tid, id, 0, 0);
    } else if (t->kind == TYPE_DOUBLE) {
        uint64_t bits;
        memcpy(&bits, &d.d, 8);
        spv_add(l->m, SPV_SEC_GLOBALS, SPV_OP_SPEC_CONSTANT, tid, id, OPS((uint32_t)bits, (uint32_t)(bits >> 32)));
    } else {
        spv_add(l->m, SPV_SEC_GLOBALS, SPV_OP_SPEC_CONSTANT, tid, id, OPS(d.u));
    }
    spv_decorate1(l->m, id, SPV_DECO_SPEC_ID, (uint32_t)layout_val(s->decl, "constant_id", 0));
    spv_name(l->m, id, s->name);
    v->value = id;
}

static void private_var(lw_t* l, sym_t* s, spv_storage_class_t sc) {
    var_t* v = var(l, s);
    ast_node_t* init = s->decl ? s->decl->a : 0;
    uint32_t c = 0;
    if (init && init->cval && (init->constness == AST_CONST_FULL)) {
        c = const_of(l, init->cval);
    } else if (init) {
        global_init_t gi = { s->decl, s };
        arr_push(l->a, &l->inits, gi);
    }
    v->sc = sc;
    v->ptr = spv_global_var(l->m, ptr_type(l, sc, ty(l, s->type)), sc, c);
    spv_name(l->m, v->ptr, s->name);
}

static void lower_globals(lw_t* l) {
    collect_locations(l);
    for (int i = 0; i < l->s->globals.len; i++) {
        sym_t* s = l->s->globals.items[i];
        if (!s->type || s->block) {
            continue;
        }
        if (s->builtin) {
            builtin_var(l, s);
            continue;
        }
        switch (s->storage) {
            case STORAGE_IN:
            case STORAGE_OUT:
                io_var(l, s);
                break;
            case STORAGE_UNIFORM:
            case STORAGE_BUFFER:
            case STORAGE_PUSH_CONSTANT:
                resource_var(l, s);
                break;
            case STORAGE_SHARED:
                private_var(l, s, SPV_SC_WORKGROUP);
                break;
            case STORAGE_GLOBAL:
                private_var(l, s, SPV_SC_PRIVATE);
                break;
            case STORAGE_CONST:
                if (!((s->constness == AST_CONST_FULL) && s->cval)) {
                    private_var(l, s, SPV_SC_PRIVATE);
                }
                break;
            case STORAGE_SPEC_CONST:
                spec_const(l, s);
                break;
            default:
                break;
        }
    }
}

// --- functions ---

static void lower_func(lw_t* l, sym_t* f) {
    ast_node_t* def = f->def;
    spv_module_t* m = l->m;
    uint32_t ptypes[MAX_ARGS];
    for (int i = 0; i < f->num_params; i++) {
        const type_t* pt = f->params[i];
        ast_node_t* pd = def->list.items[i];
        if (types_contains_opaque(pt)) {
            uint32_t fmt = (array_base(pt)->kind == TYPE_IMAGE) ? image_format(l, pd) : 0;
            ptypes[i] = ptr_type(l, SPV_SC_UNIFORM_CONSTANT, ty_full(l, pt, RULE_NONE, false, fmt));
        } else {
            ptypes[i] = ptr_type(l, SPV_SC_FUNCTION, ty(l, pt));
        }
    }
    uint32_t ops[1 + MAX_ARGS] = { ty(l, f->type) };
    for (int i = 0; i < f->num_params; i++) {
        ops[1 + i] = ptypes[i];
    }
    uint32_t ft = spv_type(m, SPV_OP_TYPE_FUNCTION, ops, 1 + f->num_params);
    uint32_t fid = var(l, f)->value;
    l->fn = spv_func_new(m, ty(l, f->type), ft, fid);
    spv_name(m, fid, f->name);
    for (int i = 0; i < f->num_params; i++) {
        uint32_t pid = spv_func_param(m, l->fn, ptypes[i]);
        ast_node_t* pd = def->list.items[i];
        if (pd->sym) {
            var_t* v = var(l, pd->sym);
            v->ptr = pid;
            v->sc = types_contains_opaque(f->params[i]) ? SPV_SC_UNIFORM_CONSTANT : SPV_SC_FUNCTION;
            if (array_base(f->params[i])->kind == TYPE_IMAGE) {
                v->format = image_format(l, pd);
            }
            spv_name(m, pid, pd->sym->name);
        }
    }
    memset(&l->fvars, 0, sizeof(l->fvars));
    l->targets.len = 0;
    begin(l, new_label(l));
    if (f == l->s->main) {
        for (int i = 0; i < l->inits.len; i++) {
            const global_init_t* gi = &l->inits.items[i];
            store(l, var(l, gi->sym)->ptr, expr(l, gi->decl->a));
        }
    }
    stmt(l, def->b);
    if (l->blk) {
        if (f->type->kind == TYPE_VOID) {
            emit0(l, SPV_OP_RETURN, 0, 0);
        } else {
            uint32_t z = spv_constant(m, SPV_OP_CONSTANT_NULL, ty(l, f->type), 0, 0);
            emit0(l, SPV_OP_RETURN_VALUE, OPS(z));
        }
        l->blk = 0;
    }
    // function variables go to the start of the first block
    spv_inst_t* vi = l->fvars.last;
    while (vi) {
        spv_inst_t* prev = vi->prev;
        spv_list_prepend(&l->fn->first->insts, vi);
        vi = prev;
    }
}

// functions called from main, main first
static void collect_funcs(lw_t* l, sym_t* f, sym_list_t* out) {
    for (int i = 0; i < out->len; i++) {
        if (out->items[i] == f) {
            return;
        }
    }
    arr_push(l->a, out, f);
    for (int i = 0; i < f->calls.len; i++) {
        collect_funcs(l, f->calls.items[i], out);
    }
}

static void workgroup_size(lw_t* l) {
    sema_t* s = l->s;
    if ((s->local_size_id[0] < 0) && (s->local_size_id[1] < 0) && (s->local_size_id[2] < 0)) {
        return;
    }
    uint32_t ut = spv_type_int(l->m, false);
    uint32_t comps[3];
    for (int i = 0; i < 3; i++) {
        if (s->local_size_id[i] >= 0) {
            comps[i] = spv_new_id(l->m);
            spv_add(l->m, SPV_SEC_GLOBALS, SPV_OP_SPEC_CONSTANT, ut, comps[i], OPS((uint32_t)s->local_size[i]));
            spv_decorate1(l->m, comps[i], SPV_DECO_SPEC_ID, (uint32_t)s->local_size_id[i]);
        } else {
            comps[i] = spv_const_uint(l->m, (uint32_t)s->local_size[i]);
        }
    }
    l->wg_size = spv_new_id(l->m);
    spv_add(l->m, SPV_SEC_GLOBALS, SPV_OP_SPEC_CONSTANT_COMPOSITE, spv_type_vector(l->m, ut, 3), l->wg_size, comps, 3);
    spv_decorate1(l->m, l->wg_size, SPV_DECO_BUILT_IN, SPV_BUILTIN_WORKGROUP_SIZE);
}

bool lower_run(sema_t* s, arena_t* a, diag_t* d, spv_module_t* out) {
    lw_t l;
    memset(&l, 0, sizeof(l));
    l.s = s;
    l.a = a;
    l.d = d;
    l.m = out;
    l.ts = &s->types;
    l.ok = true;
    spv_init(out, a);
    spv_module_t* m = out;
    spv_capability(m, SPV_CAP_SHADER);
    spv_glsl_ext(m);
    spv_add(m, SPV_SEC_MEMORY_MODEL, SPV_OP_MEMORY_MODEL, 0, 0, OPS(0, 1));
    spv_add(m, SPV_SEC_DEBUG, SPV_OP_SOURCE, 0, 0, OPS(2, 450));
    if (s->stage == STAGE_CS) {
        workgroup_size(&l);
    }
    lower_globals(&l);
    sym_list_t funcs = { 0 };
    collect_funcs(&l, s->main, &funcs);
    for (int i = 0; i < funcs.len; i++) {
        var(&l, funcs.items[i])->value = spv_new_id(m);
    }
    for (int i = 0; i < funcs.len; i++) {
        lower_func(&l, funcs.items[i]);
    }
    // entry point and execution modes
    uint32_t main_id = var(&l, s->main)->value;
    static const spv_exec_model_t models[STAGE_NUM] = { SPV_MODEL_VERTEX, SPV_MODEL_FRAGMENT, SPV_MODEL_GL_COMPUTE };
    spv_words_t ep = { 0 };
    arr_push(a, &ep, (uint32_t)models[s->stage]);
    arr_push(a, &ep, main_id);
    spv_put_str(a, &ep, STR("main"));
    for (int i = 0; i < l.iface.len; i++) {
        arr_push(a, &ep, l.iface.items[i]);
    }
    spv_add(m, SPV_SEC_ENTRY_POINT, SPV_OP_ENTRY_POINT, 0, 0, ep.items, ep.len);
    if (s->stage == STAGE_FS) {
        spv_add(m, SPV_SEC_EXECUTION_MODE, SPV_OP_EXECUTION_MODE, 0, 0, OPS(main_id, SPV_MODE_ORIGIN_UPPER_LEFT));
        if (s->early_fragment_tests) {
            spv_add(m, SPV_SEC_EXECUTION_MODE, SPV_OP_EXECUTION_MODE, 0, 0, OPS(main_id, SPV_MODE_EARLY_FRAGMENT_TESTS));
        }
        bool frag_depth = false;
        for (int i = 0; i < s->globals.len; i++) {
            frag_depth |= s->globals.items[i]->builtin && str_eq_cstr(s->globals.items[i]->name, "gl_FragDepth");
        }
        if (frag_depth) {
            spv_add(m, SPV_SEC_EXECUTION_MODE, SPV_OP_EXECUTION_MODE, 0, 0, OPS(main_id, SPV_MODE_DEPTH_REPLACING));
        }
        static const uint32_t depth_modes[] = { 0, 0, SPV_MODE_DEPTH_GREATER, SPV_MODE_DEPTH_LESS, SPV_MODE_DEPTH_UNCHANGED };
        if (depth_modes[s->depth_layout]) {
            spv_add(m, SPV_SEC_EXECUTION_MODE, SPV_OP_EXECUTION_MODE, 0, 0, OPS(main_id, depth_modes[s->depth_layout]));
        }
    } else if (s->stage == STAGE_CS) {
        spv_add(m, SPV_SEC_EXECUTION_MODE, SPV_OP_EXECUTION_MODE, 0, 0,
            OPS(main_id, SPV_MODE_LOCAL_SIZE, (uint32_t)s->local_size[0], (uint32_t)s->local_size[1], (uint32_t)s->local_size[2]));
    }
    return l.ok;
}
