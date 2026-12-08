// LLM maintained
// builtins: built-in functions, variables and constants of Vulkan GLSL 4.50
// for the vertex, fragment and compute stages (GLSL 4.50 sections 7 and 8).
// Signatures are made on demand per function name.
// See .claude/spec/03-glsl-language.md (Built-ins).
#pragma once
#include "front/types.h"

typedef enum {
    STAGE_VS,
    STAGE_FS,
    STAGE_CS,
    STAGE_NUM,
} stage_t;

#define STAGE_BIT(s) (1u << (s))
#define STAGE_ALL (STAGE_BIT(STAGE_VS) | STAGE_BIT(STAGE_FS) | STAGE_BIT(STAGE_CS))

// built-in function ids, one per function name
#define BUILTIN_FUNCS(X) \
    X(RADIANS, radians) X(DEGREES, degrees) X(SIN, sin) X(COS, cos) X(TAN, tan) \
    X(ASIN, asin) X(ACOS, acos) X(ATAN, atan) X(SINH, sinh) X(COSH, cosh) X(TANH, tanh) \
    X(ASINH, asinh) X(ACOSH, acosh) X(ATANH, atanh) \
    X(POW, pow) X(EXP, exp) X(LOG, log) X(EXP2, exp2) X(LOG2, log2) X(SQRT, sqrt) X(INVERSESQRT, inversesqrt) \
    X(ABS, abs) X(SIGN, sign) X(FLOOR, floor) X(TRUNC, trunc) X(ROUND, round) X(ROUNDEVEN, roundEven) \
    X(CEIL, ceil) X(FRACT, fract) X(MOD, mod) X(MODF, modf) X(MIN, min) X(MAX, max) X(CLAMP, clamp) \
    X(MIX, mix) X(STEP, step) X(SMOOTHSTEP, smoothstep) X(ISNAN, isnan) X(ISINF, isinf) \
    X(FLOATBITSTOINT, floatBitsToInt) X(FLOATBITSTOUINT, floatBitsToUint) \
    X(INTBITSTOFLOAT, intBitsToFloat) X(UINTBITSTOFLOAT, uintBitsToFloat) \
    X(FMA, fma) X(FREXP, frexp) X(LDEXP, ldexp) \
    X(PACKUNORM2X16, packUnorm2x16) X(PACKSNORM2X16, packSnorm2x16) X(PACKUNORM4X8, packUnorm4x8) \
    X(PACKSNORM4X8, packSnorm4x8) X(UNPACKUNORM2X16, unpackUnorm2x16) X(UNPACKSNORM2X16, unpackSnorm2x16) \
    X(UNPACKUNORM4X8, unpackUnorm4x8) X(UNPACKSNORM4X8, unpackSnorm4x8) X(PACKHALF2X16, packHalf2x16) \
    X(UNPACKHALF2X16, unpackHalf2x16) X(PACKDOUBLE2X32, packDouble2x32) X(UNPACKDOUBLE2X32, unpackDouble2x32) \
    X(LENGTH, length) X(DISTANCE, distance) X(DOT, dot) X(CROSS, cross) X(NORMALIZE, normalize) \
    X(FACEFORWARD, faceforward) X(REFLECT, reflect) X(REFRACT, refract) \
    X(MATRIXCOMPMULT, matrixCompMult) X(OUTERPRODUCT, outerProduct) X(TRANSPOSE, transpose) \
    X(DETERMINANT, determinant) X(INVERSE, inverse) \
    X(LESSTHAN, lessThan) X(LESSTHANEQUAL, lessThanEqual) X(GREATERTHAN, greaterThan) \
    X(GREATERTHANEQUAL, greaterThanEqual) X(EQUAL, equal) X(NOTEQUAL, notEqual) \
    X(ANY, any) X(ALL, all) X(NOT, not) \
    X(UADDCARRY, uaddCarry) X(USUBBORROW, usubBorrow) X(UMULEXTENDED, umulExtended) \
    X(IMULEXTENDED, imulExtended) X(BITFIELDEXTRACT, bitfieldExtract) X(BITFIELDINSERT, bitfieldInsert) \
    X(BITFIELDREVERSE, bitfieldReverse) X(BITCOUNT, bitCount) X(FINDLSB, findLSB) X(FINDMSB, findMSB) \
    X(TEXTURESIZE, textureSize) X(TEXTUREQUERYLOD, textureQueryLod) X(TEXTUREQUERYLEVELS, textureQueryLevels) \
    X(TEXTURESAMPLES, textureSamples) X(TEXTURE, texture) X(TEXTUREPROJ, textureProj) X(TEXTURELOD, textureLod) \
    X(TEXTUREOFFSET, textureOffset) X(TEXELFETCH, texelFetch) X(TEXELFETCHOFFSET, texelFetchOffset) \
    X(TEXTUREPROJOFFSET, textureProjOffset) X(TEXTURELODOFFSET, textureLodOffset) X(TEXTUREPROJLOD, textureProjLod) \
    X(TEXTUREPROJLODOFFSET, textureProjLodOffset) X(TEXTUREGRAD, textureGrad) X(TEXTUREGRADOFFSET, textureGradOffset) \
    X(TEXTUREPROJGRAD, textureProjGrad) X(TEXTUREPROJGRADOFFSET, textureProjGradOffset) \
    X(TEXTUREGATHER, textureGather) X(TEXTUREGATHEROFFSET, textureGatherOffset) X(TEXTUREGATHEROFFSETS, textureGatherOffsets) \
    X(ATOMICADD, atomicAdd) X(ATOMICMIN, atomicMin) X(ATOMICMAX, atomicMax) X(ATOMICAND, atomicAnd) \
    X(ATOMICOR, atomicOr) X(ATOMICXOR, atomicXor) X(ATOMICEXCHANGE, atomicExchange) X(ATOMICCOMPSWAP, atomicCompSwap) \
    X(IMAGESIZE, imageSize) X(IMAGESAMPLES, imageSamples) X(IMAGELOAD, imageLoad) X(IMAGESTORE, imageStore) \
    X(IMAGEATOMICADD, imageAtomicAdd) X(IMAGEATOMICMIN, imageAtomicMin) X(IMAGEATOMICMAX, imageAtomicMax) \
    X(IMAGEATOMICAND, imageAtomicAnd) X(IMAGEATOMICOR, imageAtomicOr) X(IMAGEATOMICXOR, imageAtomicXor) \
    X(IMAGEATOMICEXCHANGE, imageAtomicExchange) X(IMAGEATOMICCOMPSWAP, imageAtomicCompSwap) \
    X(DFDX, dFdx) X(DFDY, dFdy) X(DFDXFINE, dFdxFine) X(DFDYFINE, dFdyFine) X(DFDXCOARSE, dFdxCoarse) \
    X(DFDYCOARSE, dFdyCoarse) X(FWIDTH, fwidth) X(FWIDTHFINE, fwidthFine) X(FWIDTHCOARSE, fwidthCoarse) \
    X(INTERPOLATEATCENTROID, interpolateAtCentroid) X(INTERPOLATEATSAMPLE, interpolateAtSample) \
    X(INTERPOLATEATOFFSET, interpolateAtOffset) \
    X(BARRIER, barrier) X(MEMORYBARRIER, memoryBarrier) X(MEMORYBARRIERBUFFER, memoryBarrierBuffer) \
    X(MEMORYBARRIERSHARED, memoryBarrierShared) X(MEMORYBARRIERIMAGE, memoryBarrierImage) \
    X(GROUPMEMORYBARRIER, groupMemoryBarrier) X(SUBPASSLOAD, subpassLoad)

typedef enum {
    BI_NONE,
#define BUILTIN_ENUM(id, name) BI_##id,
    BUILTIN_FUNCS(BUILTIN_ENUM)
#undef BUILTIN_ENUM
    BI_NUM,
} builtin_fn_t;

#define BUILTIN_MAX_PARAMS (6)

// parameter flags
enum {
    BPARAM_OUT = (1 << 0),      // out parameter
    BPARAM_INOUT = (1 << 1),    // inout parameter
    BPARAM_CONST = (1 << 2),    // argument must be a constant expression
};

typedef struct builtin_sig_t {
    builtin_fn_t fn;
    const type_t* ret;
    int num_params;
    const type_t* params[BUILTIN_MAX_PARAMS];
    uint8_t flags[BUILTIN_MAX_PARAMS];
    uint32_t stages;            // STAGE_BIT mask
} builtin_sig_t;

typedef ARR(builtin_sig_t) builtin_sig_arr_t;

typedef enum {
    BVAR_IN,
    BVAR_OUT,
    BVAR_CONST,
} builtin_var_kind_t;

typedef struct {
    str_t name;
    builtin_var_kind_t kind;
    const type_t* type;         // unsized array for gl_ClipDistance, gl_CullDistance
    const const_val_t* value;   // BVAR_CONST
} builtin_var_t;

typedef struct {
    str_t name;
    builtin_sig_arr_t sigs;
} builtin_cache_t;

typedef struct {
    arena_t* arena;
    types_t* types;
    ARR(builtin_cache_t) cache;
} builtins_t;

void builtins_init(builtins_t* b, arena_t* a, types_t* ts);
builtin_fn_t builtins_fn_by_name(str_t name);
const char* builtins_fn_name(builtin_fn_t fn);
// all signatures of a built-in function (all stages), NULL when name is
// no built-in function
const builtin_sig_arr_t* builtins_lookup(builtins_t* b, str_t name);
// built-in variable or constant of a stage, false when there is none;
// gl_WorkGroupSize has the value (1,1,1), the caller sets the declared size
bool builtins_find_var(builtins_t* b, str_t name, stage_t stage, builtin_var_t* out);
// GLSL text of a signature, e.g. "vec4 texture(sampler2D, vec2)"
void builtins_put_sig(strbuf_t* sb, const builtin_sig_t* sig);
