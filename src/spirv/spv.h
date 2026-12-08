// LLM maintained
// spv: in-memory SPIR-V module, builder, binary writer and reader, text dump.
// Only the opcodes and enums that skcc uses. See .claude/spec/04-spirv-ir.md.
#pragma once
#include "base/str.h"
#include "base/arr.h"

#define SPV_MAGIC (0x07230203u)
#define SPV_VERSION_1_0 (0x00010000u)
// generator id: 0 (unregistered tool)
#define SPV_GENERATOR (0u)

// opcodes: X(enum suffix, name without 'Op', value, result kind, operand pattern)
// result kind: 0 no result, 1 result id, 2 result type and result id
// operand pattern (see spv.c dump): i id, I remaining ids, n literal, N remaining
// literals, s string, c capability, x execution model, e execution mode with
// literals, S storage class, d decoration with literals, D dim, F image format,
// o optional image operands, L typed constant value, g extended instruction,
// w switch targets, m memory model
#define SPV_OPCODES(X) \
    X(NOP, Nop, 0, 0, "") \
    X(UNDEF, Undef, 1, 2, "") \
    X(SOURCE, Source, 3, 0, "nn") \
    X(NAME, Name, 5, 0, "is") \
    X(MEMBER_NAME, MemberName, 6, 0, "ins") \
    X(EXT_INST_IMPORT, ExtInstImport, 11, 1, "s") \
    X(EXT_INST, ExtInst, 12, 2, "igI") \
    X(MEMORY_MODEL, MemoryModel, 14, 0, "m") \
    X(ENTRY_POINT, EntryPoint, 15, 0, "xisI") \
    X(EXECUTION_MODE, ExecutionMode, 16, 0, "ie") \
    X(CAPABILITY, Capability, 17, 0, "c") \
    X(TYPE_VOID, TypeVoid, 19, 1, "") \
    X(TYPE_BOOL, TypeBool, 20, 1, "") \
    X(TYPE_INT, TypeInt, 21, 1, "nn") \
    X(TYPE_FLOAT, TypeFloat, 22, 1, "n") \
    X(TYPE_VECTOR, TypeVector, 23, 1, "in") \
    X(TYPE_MATRIX, TypeMatrix, 24, 1, "in") \
    X(TYPE_IMAGE, TypeImage, 25, 1, "iDnnnnF") \
    X(TYPE_SAMPLER, TypeSampler, 26, 1, "") \
    X(TYPE_SAMPLED_IMAGE, TypeSampledImage, 27, 1, "i") \
    X(TYPE_ARRAY, TypeArray, 28, 1, "ii") \
    X(TYPE_RUNTIME_ARRAY, TypeRuntimeArray, 29, 1, "i") \
    X(TYPE_STRUCT, TypeStruct, 30, 1, "I") \
    X(TYPE_POINTER, TypePointer, 32, 1, "Si") \
    X(TYPE_FUNCTION, TypeFunction, 33, 1, "iI") \
    X(CONSTANT_TRUE, ConstantTrue, 41, 2, "") \
    X(CONSTANT_FALSE, ConstantFalse, 42, 2, "") \
    X(CONSTANT, Constant, 43, 2, "L") \
    X(CONSTANT_COMPOSITE, ConstantComposite, 44, 2, "I") \
    X(CONSTANT_NULL, ConstantNull, 46, 2, "") \
    X(SPEC_CONSTANT_TRUE, SpecConstantTrue, 48, 2, "") \
    X(SPEC_CONSTANT_FALSE, SpecConstantFalse, 49, 2, "") \
    X(SPEC_CONSTANT, SpecConstant, 50, 2, "L") \
    X(SPEC_CONSTANT_COMPOSITE, SpecConstantComposite, 51, 2, "I") \
    X(FUNCTION, Function, 54, 2, "ni") \
    X(FUNCTION_PARAMETER, FunctionParameter, 55, 2, "") \
    X(FUNCTION_END, FunctionEnd, 56, 0, "") \
    X(FUNCTION_CALL, FunctionCall, 57, 2, "iI") \
    X(VARIABLE, Variable, 59, 2, "SI") \
    X(IMAGE_TEXEL_POINTER, ImageTexelPointer, 60, 2, "iii") \
    X(LOAD, Load, 61, 2, "iN") \
    X(STORE, Store, 62, 0, "iiN") \
    X(ACCESS_CHAIN, AccessChain, 65, 2, "iI") \
    X(ARRAY_LENGTH, ArrayLength, 68, 2, "in") \
    X(DECORATE, Decorate, 71, 0, "id") \
    X(MEMBER_DECORATE, MemberDecorate, 72, 0, "ind") \
    X(VECTOR_EXTRACT_DYNAMIC, VectorExtractDynamic, 77, 2, "ii") \
    X(VECTOR_INSERT_DYNAMIC, VectorInsertDynamic, 78, 2, "iii") \
    X(VECTOR_SHUFFLE, VectorShuffle, 79, 2, "iiN") \
    X(COMPOSITE_CONSTRUCT, CompositeConstruct, 80, 2, "I") \
    X(COMPOSITE_EXTRACT, CompositeExtract, 81, 2, "iN") \
    X(COMPOSITE_INSERT, CompositeInsert, 82, 2, "iiN") \
    X(COPY_OBJECT, CopyObject, 83, 2, "i") \
    X(TRANSPOSE, Transpose, 84, 2, "i") \
    X(SAMPLED_IMAGE, SampledImage, 86, 2, "ii") \
    X(IMAGE_SAMPLE_IMPLICIT_LOD, ImageSampleImplicitLod, 87, 2, "iio") \
    X(IMAGE_SAMPLE_EXPLICIT_LOD, ImageSampleExplicitLod, 88, 2, "iio") \
    X(IMAGE_SAMPLE_DREF_IMPLICIT_LOD, ImageSampleDrefImplicitLod, 89, 2, "iiio") \
    X(IMAGE_SAMPLE_DREF_EXPLICIT_LOD, ImageSampleDrefExplicitLod, 90, 2, "iiio") \
    X(IMAGE_SAMPLE_PROJ_IMPLICIT_LOD, ImageSampleProjImplicitLod, 91, 2, "iio") \
    X(IMAGE_SAMPLE_PROJ_EXPLICIT_LOD, ImageSampleProjExplicitLod, 92, 2, "iio") \
    X(IMAGE_SAMPLE_PROJ_DREF_IMPLICIT_LOD, ImageSampleProjDrefImplicitLod, 93, 2, "iiio") \
    X(IMAGE_SAMPLE_PROJ_DREF_EXPLICIT_LOD, ImageSampleProjDrefExplicitLod, 94, 2, "iiio") \
    X(IMAGE_FETCH, ImageFetch, 95, 2, "iio") \
    X(IMAGE_GATHER, ImageGather, 96, 2, "iiio") \
    X(IMAGE_DREF_GATHER, ImageDrefGather, 97, 2, "iiio") \
    X(IMAGE_READ, ImageRead, 98, 2, "iio") \
    X(IMAGE_WRITE, ImageWrite, 99, 0, "iiio") \
    X(IMAGE, Image, 100, 2, "i") \
    X(IMAGE_QUERY_SIZE_LOD, ImageQuerySizeLod, 103, 2, "ii") \
    X(IMAGE_QUERY_SIZE, ImageQuerySize, 104, 2, "i") \
    X(IMAGE_QUERY_LOD, ImageQueryLod, 105, 2, "ii") \
    X(IMAGE_QUERY_LEVELS, ImageQueryLevels, 106, 2, "i") \
    X(IMAGE_QUERY_SAMPLES, ImageQuerySamples, 107, 2, "i") \
    X(CONVERT_F_TO_U, ConvertFToU, 109, 2, "i") \
    X(CONVERT_F_TO_S, ConvertFToS, 110, 2, "i") \
    X(CONVERT_S_TO_F, ConvertSToF, 111, 2, "i") \
    X(CONVERT_U_TO_F, ConvertUToF, 112, 2, "i") \
    X(F_CONVERT, FConvert, 115, 2, "i") \
    X(BITCAST, Bitcast, 124, 2, "i") \
    X(S_NEGATE, SNegate, 126, 2, "i") \
    X(F_NEGATE, FNegate, 127, 2, "i") \
    X(I_ADD, IAdd, 128, 2, "ii") \
    X(F_ADD, FAdd, 129, 2, "ii") \
    X(I_SUB, ISub, 130, 2, "ii") \
    X(F_SUB, FSub, 131, 2, "ii") \
    X(I_MUL, IMul, 132, 2, "ii") \
    X(F_MUL, FMul, 133, 2, "ii") \
    X(U_DIV, UDiv, 134, 2, "ii") \
    X(S_DIV, SDiv, 135, 2, "ii") \
    X(F_DIV, FDiv, 136, 2, "ii") \
    X(U_MOD, UMod, 137, 2, "ii") \
    X(S_REM, SRem, 138, 2, "ii") \
    X(S_MOD, SMod, 139, 2, "ii") \
    X(F_REM, FRem, 140, 2, "ii") \
    X(F_MOD, FMod, 141, 2, "ii") \
    X(VECTOR_TIMES_SCALAR, VectorTimesScalar, 142, 2, "ii") \
    X(MATRIX_TIMES_SCALAR, MatrixTimesScalar, 143, 2, "ii") \
    X(VECTOR_TIMES_MATRIX, VectorTimesMatrix, 144, 2, "ii") \
    X(MATRIX_TIMES_VECTOR, MatrixTimesVector, 145, 2, "ii") \
    X(MATRIX_TIMES_MATRIX, MatrixTimesMatrix, 146, 2, "ii") \
    X(OUTER_PRODUCT, OuterProduct, 147, 2, "ii") \
    X(DOT, Dot, 148, 2, "ii") \
    X(I_ADD_CARRY, IAddCarry, 149, 2, "ii") \
    X(I_SUB_BORROW, ISubBorrow, 150, 2, "ii") \
    X(U_MUL_EXTENDED, UMulExtended, 151, 2, "ii") \
    X(S_MUL_EXTENDED, SMulExtended, 152, 2, "ii") \
    X(ANY, Any, 154, 2, "i") \
    X(ALL, All, 155, 2, "i") \
    X(IS_NAN, IsNan, 156, 2, "i") \
    X(IS_INF, IsInf, 157, 2, "i") \
    X(LOGICAL_EQUAL, LogicalEqual, 164, 2, "ii") \
    X(LOGICAL_NOT_EQUAL, LogicalNotEqual, 165, 2, "ii") \
    X(LOGICAL_OR, LogicalOr, 166, 2, "ii") \
    X(LOGICAL_AND, LogicalAnd, 167, 2, "ii") \
    X(LOGICAL_NOT, LogicalNot, 168, 2, "i") \
    X(SELECT, Select, 169, 2, "iii") \
    X(I_EQUAL, IEqual, 170, 2, "ii") \
    X(I_NOT_EQUAL, INotEqual, 171, 2, "ii") \
    X(U_GREATER_THAN, UGreaterThan, 172, 2, "ii") \
    X(S_GREATER_THAN, SGreaterThan, 173, 2, "ii") \
    X(U_GREATER_THAN_EQUAL, UGreaterThanEqual, 174, 2, "ii") \
    X(S_GREATER_THAN_EQUAL, SGreaterThanEqual, 175, 2, "ii") \
    X(U_LESS_THAN, ULessThan, 176, 2, "ii") \
    X(S_LESS_THAN, SLessThan, 177, 2, "ii") \
    X(U_LESS_THAN_EQUAL, ULessThanEqual, 178, 2, "ii") \
    X(S_LESS_THAN_EQUAL, SLessThanEqual, 179, 2, "ii") \
    X(F_ORD_EQUAL, FOrdEqual, 180, 2, "ii") \
    X(F_ORD_NOT_EQUAL, FOrdNotEqual, 182, 2, "ii") \
    X(F_UNORD_NOT_EQUAL, FUnordNotEqual, 183, 2, "ii") \
    X(F_ORD_LESS_THAN, FOrdLessThan, 184, 2, "ii") \
    X(F_ORD_GREATER_THAN, FOrdGreaterThan, 186, 2, "ii") \
    X(F_ORD_LESS_THAN_EQUAL, FOrdLessThanEqual, 188, 2, "ii") \
    X(F_ORD_GREATER_THAN_EQUAL, FOrdGreaterThanEqual, 190, 2, "ii") \
    X(SHIFT_RIGHT_LOGICAL, ShiftRightLogical, 194, 2, "ii") \
    X(SHIFT_RIGHT_ARITHMETIC, ShiftRightArithmetic, 195, 2, "ii") \
    X(SHIFT_LEFT_LOGICAL, ShiftLeftLogical, 196, 2, "ii") \
    X(BITWISE_OR, BitwiseOr, 197, 2, "ii") \
    X(BITWISE_XOR, BitwiseXor, 198, 2, "ii") \
    X(BITWISE_AND, BitwiseAnd, 199, 2, "ii") \
    X(NOT, Not, 200, 2, "i") \
    X(BIT_FIELD_INSERT, BitFieldInsert, 201, 2, "iiii") \
    X(BIT_FIELD_S_EXTRACT, BitFieldSExtract, 202, 2, "iii") \
    X(BIT_FIELD_U_EXTRACT, BitFieldUExtract, 203, 2, "iii") \
    X(BIT_REVERSE, BitReverse, 204, 2, "i") \
    X(BIT_COUNT, BitCount, 205, 2, "i") \
    X(DPDX, DPdx, 207, 2, "i") \
    X(DPDY, DPdy, 208, 2, "i") \
    X(FWIDTH, Fwidth, 209, 2, "i") \
    X(DPDX_FINE, DPdxFine, 210, 2, "i") \
    X(DPDY_FINE, DPdyFine, 211, 2, "i") \
    X(FWIDTH_FINE, FwidthFine, 212, 2, "i") \
    X(DPDX_COARSE, DPdxCoarse, 213, 2, "i") \
    X(DPDY_COARSE, DPdyCoarse, 214, 2, "i") \
    X(FWIDTH_COARSE, FwidthCoarse, 215, 2, "i") \
    X(CONTROL_BARRIER, ControlBarrier, 224, 0, "iii") \
    X(MEMORY_BARRIER, MemoryBarrier, 225, 0, "ii") \
    X(ATOMIC_EXCHANGE, AtomicExchange, 229, 2, "iiii") \
    X(ATOMIC_COMPARE_EXCHANGE, AtomicCompareExchange, 230, 2, "iiiiii") \
    X(ATOMIC_I_ADD, AtomicIAdd, 234, 2, "iiii") \
    X(ATOMIC_S_MIN, AtomicSMin, 236, 2, "iiii") \
    X(ATOMIC_U_MIN, AtomicUMin, 237, 2, "iiii") \
    X(ATOMIC_S_MAX, AtomicSMax, 238, 2, "iiii") \
    X(ATOMIC_U_MAX, AtomicUMax, 239, 2, "iiii") \
    X(ATOMIC_AND, AtomicAnd, 240, 2, "iiii") \
    X(ATOMIC_OR, AtomicOr, 241, 2, "iiii") \
    X(ATOMIC_XOR, AtomicXor, 242, 2, "iiii") \
    X(LOOP_MERGE, LoopMerge, 246, 0, "iin") \
    X(SELECTION_MERGE, SelectionMerge, 247, 0, "in") \
    X(LABEL, Label, 248, 1, "") \
    X(BRANCH, Branch, 249, 0, "i") \
    X(BRANCH_CONDITIONAL, BranchConditional, 250, 0, "iiiN") \
    X(SWITCH, Switch, 251, 0, "iiw") \
    X(KILL, Kill, 252, 0, "") \
    X(RETURN, Return, 253, 0, "") \
    X(RETURN_VALUE, ReturnValue, 254, 0, "i") \
    X(UNREACHABLE, Unreachable, 255, 0, "")

typedef enum {
#define SPV_OP_ENUM(e, name, value, res, pat) SPV_OP_##e = value,
    SPV_OPCODES(SPV_OP_ENUM)
#undef SPV_OP_ENUM
} spv_op_t;

// GLSL.std.450 extended instructions
#define SPV_GLSL_INSTS(X) \
    X(ROUND, Round, 1) X(ROUND_EVEN, RoundEven, 2) X(TRUNC, Trunc, 3) X(F_ABS, FAbs, 4) \
    X(S_ABS, SAbs, 5) X(F_SIGN, FSign, 6) X(S_SIGN, SSign, 7) X(FLOOR, Floor, 8) X(CEIL, Ceil, 9) \
    X(FRACT, Fract, 10) X(RADIANS, Radians, 11) X(DEGREES, Degrees, 12) X(SIN, Sin, 13) \
    X(COS, Cos, 14) X(TAN, Tan, 15) X(ASIN, Asin, 16) X(ACOS, Acos, 17) X(ATAN, Atan, 18) \
    X(SINH, Sinh, 19) X(COSH, Cosh, 20) X(TANH, Tanh, 21) X(ASINH, Asinh, 22) X(ACOSH, Acosh, 23) \
    X(ATANH, Atanh, 24) X(ATAN2, Atan2, 25) X(POW, Pow, 26) X(EXP, Exp, 27) X(LOG, Log, 28) \
    X(EXP2, Exp2, 29) X(LOG2, Log2, 30) X(SQRT, Sqrt, 31) X(INVERSE_SQRT, InverseSqrt, 32) \
    X(DETERMINANT, Determinant, 33) X(MATRIX_INVERSE, MatrixInverse, 34) X(MODF_STRUCT, ModfStruct, 36) \
    X(F_MIN, FMin, 37) X(U_MIN, UMin, 38) X(S_MIN, SMin, 39) X(F_MAX, FMax, 40) X(U_MAX, UMax, 41) \
    X(S_MAX, SMax, 42) X(F_CLAMP, FClamp, 43) X(U_CLAMP, UClamp, 44) X(S_CLAMP, SClamp, 45) \
    X(F_MIX, FMix, 46) X(STEP, Step, 48) X(SMOOTH_STEP, SmoothStep, 49) X(FMA, Fma, 50) \
    X(FREXP_STRUCT, FrexpStruct, 52) X(LDEXP, Ldexp, 53) X(PACK_SNORM_4X8, PackSnorm4x8, 54) \
    X(PACK_UNORM_4X8, PackUnorm4x8, 55) X(PACK_SNORM_2X16, PackSnorm2x16, 56) \
    X(PACK_UNORM_2X16, PackUnorm2x16, 57) X(PACK_HALF_2X16, PackHalf2x16, 58) \
    X(PACK_DOUBLE_2X32, PackDouble2x32, 59) X(UNPACK_SNORM_2X16, UnpackSnorm2x16, 60) \
    X(UNPACK_UNORM_2X16, UnpackUnorm2x16, 61) X(UNPACK_HALF_2X16, UnpackHalf2x16, 62) \
    X(UNPACK_SNORM_4X8, UnpackSnorm4x8, 63) X(UNPACK_UNORM_4X8, UnpackUnorm4x8, 64) \
    X(UNPACK_DOUBLE_2X32, UnpackDouble2x32, 65) X(LENGTH, Length, 66) X(DISTANCE, Distance, 67) \
    X(CROSS, Cross, 68) X(NORMALIZE, Normalize, 69) X(FACE_FORWARD, FaceForward, 70) \
    X(REFLECT, Reflect, 71) X(REFRACT, Refract, 72) X(FIND_I_LSB, FindILsb, 73) \
    X(FIND_S_MSB, FindSMsb, 74) X(FIND_U_MSB, FindUMsb, 75) \
    X(INTERPOLATE_AT_CENTROID, InterpolateAtCentroid, 76) X(INTERPOLATE_AT_SAMPLE, InterpolateAtSample, 77) \
    X(INTERPOLATE_AT_OFFSET, InterpolateAtOffset, 78)

typedef enum {
#define SPV_GLSL_ENUM(e, name, value) SPV_GLSL_##e = value,
    SPV_GLSL_INSTS(SPV_GLSL_ENUM)
#undef SPV_GLSL_ENUM
} spv_glsl_t;

typedef enum {
    SPV_MODEL_VERTEX = 0,
    SPV_MODEL_FRAGMENT = 4,
    SPV_MODEL_GL_COMPUTE = 5,
} spv_exec_model_t;

typedef enum {
    SPV_MODE_ORIGIN_UPPER_LEFT = 7,
    SPV_MODE_EARLY_FRAGMENT_TESTS = 9,
    SPV_MODE_DEPTH_REPLACING = 12,
    SPV_MODE_DEPTH_GREATER = 14,
    SPV_MODE_DEPTH_LESS = 15,
    SPV_MODE_DEPTH_UNCHANGED = 16,
    SPV_MODE_LOCAL_SIZE = 17,
} spv_exec_mode_t;

typedef enum {
    SPV_SC_UNIFORM_CONSTANT = 0,
    SPV_SC_INPUT = 1,
    SPV_SC_UNIFORM = 2,
    SPV_SC_OUTPUT = 3,
    SPV_SC_WORKGROUP = 4,
    SPV_SC_PRIVATE = 6,
    SPV_SC_FUNCTION = 7,
    SPV_SC_PUSH_CONSTANT = 9,
    SPV_SC_IMAGE = 11,
} spv_storage_class_t;

typedef enum {
    SPV_DIM_1D = 0,
    SPV_DIM_2D = 1,
    SPV_DIM_3D = 2,
    SPV_DIM_CUBE = 3,
    SPV_DIM_RECT = 4,
    SPV_DIM_BUFFER = 5,
    SPV_DIM_SUBPASS_DATA = 6,
} spv_dim_t;

typedef enum {
    SPV_DECO_SPEC_ID = 1,
    SPV_DECO_BLOCK = 2,
    SPV_DECO_BUFFER_BLOCK = 3,
    SPV_DECO_ROW_MAJOR = 4,
    SPV_DECO_COL_MAJOR = 5,
    SPV_DECO_ARRAY_STRIDE = 6,
    SPV_DECO_MATRIX_STRIDE = 7,
    SPV_DECO_BUILT_IN = 11,
    SPV_DECO_NO_PERSPECTIVE = 13,
    SPV_DECO_FLAT = 14,
    SPV_DECO_CENTROID = 16,
    SPV_DECO_SAMPLE = 17,
    SPV_DECO_INVARIANT = 18,
    SPV_DECO_RESTRICT = 19,
    SPV_DECO_VOLATILE = 21,
    SPV_DECO_COHERENT = 23,
    SPV_DECO_NON_WRITABLE = 24,
    SPV_DECO_NON_READABLE = 25,
    SPV_DECO_LOCATION = 30,
    SPV_DECO_COMPONENT = 31,
    SPV_DECO_INDEX = 32,
    SPV_DECO_BINDING = 33,
    SPV_DECO_DESCRIPTOR_SET = 34,
    SPV_DECO_OFFSET = 35,
    SPV_DECO_INPUT_ATTACHMENT_INDEX = 43,
} spv_decoration_t;

typedef enum {
    SPV_BUILTIN_POSITION = 0,
    SPV_BUILTIN_POINT_SIZE = 1,
    SPV_BUILTIN_CLIP_DISTANCE = 3,
    SPV_BUILTIN_CULL_DISTANCE = 4,
    SPV_BUILTIN_PRIMITIVE_ID = 7,
    SPV_BUILTIN_LAYER = 9,
    SPV_BUILTIN_VIEWPORT_INDEX = 10,
    SPV_BUILTIN_FRAG_COORD = 15,
    SPV_BUILTIN_POINT_COORD = 16,
    SPV_BUILTIN_FRONT_FACING = 17,
    SPV_BUILTIN_SAMPLE_ID = 18,
    SPV_BUILTIN_SAMPLE_POSITION = 19,
    SPV_BUILTIN_SAMPLE_MASK = 20,
    SPV_BUILTIN_FRAG_DEPTH = 22,
    SPV_BUILTIN_HELPER_INVOCATION = 23,
    SPV_BUILTIN_NUM_WORKGROUPS = 24,
    SPV_BUILTIN_WORKGROUP_SIZE = 25,
    SPV_BUILTIN_WORKGROUP_ID = 26,
    SPV_BUILTIN_LOCAL_INVOCATION_ID = 27,
    SPV_BUILTIN_GLOBAL_INVOCATION_ID = 28,
    SPV_BUILTIN_LOCAL_INVOCATION_INDEX = 29,
    SPV_BUILTIN_VERTEX_INDEX = 42,
    SPV_BUILTIN_INSTANCE_INDEX = 43,
} spv_builtin_t;

typedef enum {
    SPV_CAP_MATRIX = 0,
    SPV_CAP_SHADER = 1,
    SPV_CAP_GEOMETRY = 2,
    SPV_CAP_FLOAT64 = 10,
    SPV_CAP_IMAGE_GATHER_EXTENDED = 25,
    SPV_CAP_STORAGE_IMAGE_MULTISAMPLE = 27,
    SPV_CAP_CLIP_DISTANCE = 32,
    SPV_CAP_CULL_DISTANCE = 33,
    SPV_CAP_IMAGE_CUBE_ARRAY = 34,
    SPV_CAP_SAMPLE_RATE_SHADING = 35,
    SPV_CAP_IMAGE_RECT = 36,
    SPV_CAP_SAMPLED_RECT = 37,
    SPV_CAP_INPUT_ATTACHMENT = 40,
    SPV_CAP_SAMPLED_1D = 43,
    SPV_CAP_IMAGE_1D = 44,
    SPV_CAP_SAMPLED_CUBE_ARRAY = 45,
    SPV_CAP_SAMPLED_BUFFER = 46,
    SPV_CAP_IMAGE_BUFFER = 47,
    SPV_CAP_IMAGE_MS_ARRAY = 48,
    SPV_CAP_STORAGE_IMAGE_EXTENDED_FORMATS = 49,
    SPV_CAP_IMAGE_QUERY = 50,
    SPV_CAP_DERIVATIVE_CONTROL = 51,
    SPV_CAP_INTERPOLATION_FUNCTION = 52,
    SPV_CAP_STORAGE_IMAGE_READ_WITHOUT_FORMAT = 55,
    SPV_CAP_STORAGE_IMAGE_WRITE_WITHOUT_FORMAT = 56,
    SPV_CAP_MULTI_VIEWPORT = 57,
} spv_capability_t;

// image operand mask bits
enum {
    SPV_IMAGE_OP_BIAS = 0x1,
    SPV_IMAGE_OP_LOD = 0x2,
    SPV_IMAGE_OP_GRAD = 0x4,
    SPV_IMAGE_OP_CONST_OFFSET = 0x8,
    SPV_IMAGE_OP_OFFSET = 0x10,
    SPV_IMAGE_OP_CONST_OFFSETS = 0x20,
    SPV_IMAGE_OP_SAMPLE = 0x40,
};

// scopes and memory semantics
enum {
    SPV_SCOPE_DEVICE = 1,
    SPV_SCOPE_WORKGROUP = 2,
    SPV_SEM_ACQUIRE_RELEASE = 0x8,
    SPV_SEM_UNIFORM_MEMORY = 0x40,
    SPV_SEM_WORKGROUP_MEMORY = 0x100,
    SPV_SEM_ATOMIC_COUNTER_MEMORY = 0x400,
    SPV_SEM_IMAGE_MEMORY = 0x800,
};

// sections of a module, in binary order (functions follow)
typedef enum {
    SPV_SEC_CAPABILITY,
    SPV_SEC_EXT_INST_IMPORT,
    SPV_SEC_MEMORY_MODEL,
    SPV_SEC_ENTRY_POINT,
    SPV_SEC_EXECUTION_MODE,
    SPV_SEC_DEBUG,
    SPV_SEC_ANNOTATION,
    SPV_SEC_GLOBALS,        // types, constants, global variables
    SPV_SEC_NUM,
} spv_section_t;

// instruction flags
enum {
    SPV_INST_DISTINCT = (1 << 0),   // type or constant that unique lookup skips
};

typedef struct spv_inst_t spv_inst_t;
struct spv_inst_t {
    spv_inst_t* prev;
    spv_inst_t* next;
    uint16_t op;
    uint16_t flags;
    uint32_t type;          // result type id, 0: none
    uint32_t id;            // result id, 0: none
    int num_ops;
    uint32_t* ops;          // operand words
};

typedef struct {
    spv_inst_t* first;
    spv_inst_t* last;
} spv_list_t;

typedef struct spv_block_t spv_block_t;
struct spv_block_t {
    spv_block_t* prev;
    spv_block_t* next;
    uint32_t label;
    spv_list_t insts;       // the last instruction is the terminator
};

typedef struct spv_func_t spv_func_t;
struct spv_func_t {
    spv_func_t* prev;
    spv_func_t* next;
    spv_inst_t* def;        // OpFunction
    spv_list_t params;      // OpFunctionParameter
    spv_block_t* first;
    spv_block_t* last;
};

typedef struct {
    arena_t* arena;
    uint32_t version;
    uint32_t generator;
    uint32_t bound;         // highest id + 1
    spv_list_t sections[SPV_SEC_NUM];
    spv_func_t* first_func;
    spv_func_t* last_func;
    ARR(spv_inst_t*) defs;  // id -> defining instruction (NULL for labels)
    uint32_t glsl_ext;      // id of the GLSL.std.450 import, 0: none
} spv_module_t;

void spv_init(spv_module_t* m, arena_t* a);
uint32_t spv_new_id(spv_module_t* m);
// defining instruction of an id, NULL when there is none
spv_inst_t* spv_def(const spv_module_t* m, uint32_t id);
const char* spv_op_name(uint16_t op);
// 0 no result, 1 result id, 2 result type and result id, -1 unknown opcode
int spv_op_result_kind(uint16_t op);

// instructions and lists
spv_inst_t* spv_new_inst(spv_module_t* m, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops);
void spv_list_append(spv_list_t* l, spv_inst_t* inst);
void spv_list_prepend(spv_list_t* l, spv_inst_t* inst);
void spv_list_insert_before(spv_list_t* l, spv_inst_t* before, spv_inst_t* inst);
void spv_list_remove(spv_list_t* l, spv_inst_t* inst);
// append an instruction to a module section
spv_inst_t* spv_add(spv_module_t* m, spv_section_t sec, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops);
// string literal as operand words, appended to the array
typedef ARR(uint32_t) spv_words_t;
void spv_put_str(arena_t* a, spv_words_t* w, str_t s);

// module level
void spv_capability(spv_module_t* m, spv_capability_t cap);
uint32_t spv_glsl_ext(spv_module_t* m);
void spv_name(spv_module_t* m, uint32_t id, str_t name);
void spv_member_name(spv_module_t* m, uint32_t id, int member, str_t name);
void spv_decorate(spv_module_t* m, uint32_t id, spv_decoration_t deco, const uint32_t* lits, int num_lits);
void spv_decorate1(spv_module_t* m, uint32_t id, spv_decoration_t deco, uint32_t lit);
void spv_member_decorate(spv_module_t* m, uint32_t id, int member, spv_decoration_t deco, const uint32_t* lits, int num_lits);

// unique types and constants: the same operands give the same id
uint32_t spv_type(spv_module_t* m, uint16_t op, const uint32_t* ops, int num_ops);
// a new type that unique lookup never returns (decorated arrays, structs)
uint32_t spv_type_distinct(spv_module_t* m, uint16_t op, const uint32_t* ops, int num_ops);
uint32_t spv_type_void(spv_module_t* m);
uint32_t spv_type_bool(spv_module_t* m);
uint32_t spv_type_int(spv_module_t* m, bool is_signed);
uint32_t spv_type_float(spv_module_t* m, int width);
uint32_t spv_type_vector(spv_module_t* m, uint32_t elem, int n);
uint32_t spv_type_pointer(spv_module_t* m, spv_storage_class_t sc, uint32_t type);
uint32_t spv_constant(spv_module_t* m, uint16_t op, uint32_t type, const uint32_t* ops, int num_ops);
uint32_t spv_const_int(spv_module_t* m, int32_t v);
uint32_t spv_const_uint(spv_module_t* m, uint32_t v);
uint32_t spv_const_float(spv_module_t* m, float v);
uint32_t spv_const_bool(spv_module_t* m, bool v);

// global variable in SPV_SEC_GLOBALS, init 0: none
uint32_t spv_global_var(spv_module_t* m, uint32_t ptr_type, spv_storage_class_t sc, uint32_t init);

// functions and blocks
spv_func_t* spv_func_new(spv_module_t* m, uint32_t ret_type, uint32_t func_type, uint32_t id);
uint32_t spv_func_param(spv_module_t* m, spv_func_t* f, uint32_t type);
spv_block_t* spv_block_new(spv_module_t* m, spv_func_t* f, uint32_t label);
spv_inst_t* spv_emit(spv_module_t* m, spv_block_t* b, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops);
// terminator of a block, or NULL
spv_inst_t* spv_block_terminator(const spv_block_t* b);
bool spv_is_terminator(uint16_t op);

// operand indices that hold ids (not literals), returns the count;
// idx needs room for inst->num_ops entries
int spv_id_operands(const spv_inst_t* inst, int* idx);

// image formats (SPIR-V ImageFormat values 1..39)
// GLSL layout name ("rgba8"), NULL when unknown
const char* spv_image_format_name(uint32_t format);
// format of a GLSL layout name (case is ignored), 0 when unknown
uint32_t spv_image_format_from_name(str_t name);
// needs the StorageImageExtendedFormats capability
bool spv_image_format_extended(uint32_t format);

// binary
void spv_write(const spv_module_t* m, arena_t* a, spv_words_t* out);
// parse a binary of the skcc subset, false on error (message in err)
bool spv_read(spv_module_t* m, arena_t* a, const uint32_t* words, int num_words, strbuf_t* err);
// text listing, one instruction per line, ids as %N
void spv_dump(const spv_module_t* m, strbuf_t* sb);
