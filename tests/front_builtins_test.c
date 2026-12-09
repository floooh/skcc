// LLM maintained
#include "test.h"

static _skcc_types_t builtins_ts;
static _skcc_builtins_t bi;

static void builtins_init(void) {
    _skcc_types_init(&builtins_ts, t_arena());
    _skcc_builtins_init(&bi, t_arena(), &builtins_ts);
}

// stage mask of the signature with this text, 0 when there is none
static uint32_t sig_stages(const char* name, const char* text) {
    const _skcc_builtin_sig_arr_t* sigs = _skcc_builtins_lookup(&bi, _skcc_str_from_cstr(name));
    for (int i = 0; sigs && (i < sigs->len); i++) {
        _skcc_strbuf_t sb;
        _skcc_sb_init(&sb, t_arena());
        _skcc_builtins_put_sig(&sb, &sigs->items[i]);
        if (_skcc_str_eq_cstr(_skcc_sb_str(&sb), text)) {
            return sigs->items[i].stages;
        }
    }
    return 0;
}

#define T_SIG(name, text) do { \
    test_state.num_checks++; \
    if (sig_stages(name, text) == 0) { test_failf(__FILE__, __LINE__, "missing signature: %s", text); return; } \
} while (0)

#define T_NO_SIG(name, text) do { \
    test_state.num_checks++; \
    if (sig_stages(name, text) != 0) { test_failf(__FILE__, __LINE__, "unexpected signature: %s", text); return; } \
} while (0)

TEST(builtins_names) {
    T_ASSERT(_skcc_builtins_fn_by_name(_SKCC_STR("texture")) == _SKCC_BI_TEXTURE);
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_builtins_fn_name(_SKCC_BI_DFDXCOARSE)), "dFdxCoarse");
    T_ASSERT(_skcc_builtins_fn_by_name(_SKCC_STR("noise1")) == _SKCC_BI_NONE);
    builtins_init();
    T_ASSERT(_skcc_builtins_lookup(&bi, _SKCC_STR("foo")) == 0);
    T_ASSERT(_skcc_builtins_lookup(&bi, _SKCC_STR("sin")) == _skcc_builtins_lookup(&bi, _SKCC_STR("sin")));
}

TEST(builtins_generic) {
    builtins_init();
    T_EQ_INT(_skcc_builtins_lookup(&bi, _SKCC_STR("sin"))->len, 4);
    // min: (genX, genX) and (genX, scalar) for 4 scalar kinds, the scalar forms once
    T_EQ_INT(_skcc_builtins_lookup(&bi, _SKCC_STR("min"))->len, 28);
    T_SIG("min", "vec3 min(vec3, float)");
    T_SIG("min", "uvec2 min(uvec2, uvec2)");
    T_SIG("mix", "vec4 mix(vec4, vec4, bvec4)");
    T_SIG("modf", "vec2 modf(vec2, out vec2)");
    T_SIG("frexp", "dvec3 frexp(dvec3, out ivec3)");
    T_SIG("length", "double length(dvec4)");
    T_SIG("cross", "vec3 cross(vec3, vec3)");
    T_NO_SIG("cross", "vec2 cross(vec2, vec2)");
    T_SIG("outerProduct", "mat2x3 outerProduct(vec3, vec2)");
    T_SIG("transpose", "mat3x2 transpose(mat2x3)");
    T_SIG("determinant", "double determinant(dmat3)");
    T_NO_SIG("inverse", "mat2x3 inverse(mat2x3)");
    T_SIG("lessThan", "bvec3 lessThan(uvec3, uvec3)");
    T_NO_SIG("lessThan", "bool lessThan(float, float)");
    T_SIG("equal", "bvec2 equal(bvec2, bvec2)");
    T_SIG("umulExtended", "void umulExtended(uvec2, uvec2, out uvec2, out uvec2)");
    T_SIG("bitCount", "ivec4 bitCount(uvec4)");
    T_SIG("atomicCompSwap", "int atomicCompSwap(inout int, int, int)");
    T_SIG("unpackDouble2x32", "uvec2 unpackDouble2x32(double)");
    T_EQ_INT(sig_stages("dFdx", "float dFdx(float)"), _SKCC_STAGE_BIT(_SKCC_STAGE_FS));
    T_EQ_INT(sig_stages("barrier", "void barrier()"), _SKCC_STAGE_BIT(_SKCC_STAGE_CS));
    T_EQ_INT(sig_stages("memoryBarrier", "void memoryBarrier()"), _SKCC_STAGE_ALL);
}

TEST(builtins_texture) {
    builtins_init();
    T_EQ_INT(sig_stages("texture", "vec4 texture(sampler2D, vec2)"), _SKCC_STAGE_ALL);
    T_EQ_INT(sig_stages("texture", "vec4 texture(sampler2D, vec2, float)"), _SKCC_STAGE_BIT(_SKCC_STAGE_FS));
    T_SIG("texture", "ivec4 texture(isampler3D, vec3)");
    T_SIG("texture", "float texture(sampler2DShadow, vec3)");
    T_SIG("texture", "float texture(sampler1DShadow, vec3)");
    T_SIG("texture", "float texture(samplerCubeShadow, vec4, float)");
    T_SIG("texture", "float texture(samplerCubeArrayShadow, vec4, float)");
    T_NO_SIG("texture", "float texture(sampler2DArrayShadow, vec4, float)");
    T_SIG("texture", "vec4 texture(sampler2DRect, vec2)");
    T_NO_SIG("texture", "vec4 texture(sampler2DRect, vec2, float)");
    T_NO_SIG("texture", "vec4 texture(samplerBuffer, float)");
    T_SIG("textureProj", "vec4 textureProj(sampler2D, vec3)");
    T_SIG("textureProj", "vec4 textureProj(sampler2D, vec4)");
    T_SIG("textureProj", "float textureProj(sampler2DShadow, vec4)");
    T_NO_SIG("textureProj", "vec4 textureProj(sampler2DArray, vec4)");
    T_SIG("textureLod", "vec4 textureLod(samplerCubeArray, vec4, float)");
    T_SIG("textureLod", "float textureLod(sampler1DArrayShadow, vec3, float)");
    T_NO_SIG("textureLod", "float textureLod(sampler2DArrayShadow, vec4, float)");
    T_SIG("textureOffset", "vec4 textureOffset(sampler2D, vec2, const ivec2)");
    T_SIG("textureOffset", "float textureOffset(sampler2DArrayShadow, vec4, const ivec2)");
    T_SIG("texelFetch", "vec4 texelFetch(sampler2D, ivec2, int)");
    T_SIG("texelFetch", "uvec4 texelFetch(usamplerBuffer, int)");
    T_SIG("texelFetch", "vec4 texelFetch(sampler2DMSArray, ivec3, int)");
    T_NO_SIG("texelFetch", "vec4 texelFetch(samplerCube, ivec3, int)");
    T_SIG("texelFetchOffset", "vec4 texelFetchOffset(sampler2DRect, ivec2, const ivec2)");
    T_SIG("textureGrad", "float textureGrad(samplerCubeShadow, vec4, vec3, vec3)");
    T_SIG("textureGradOffset", "float textureGradOffset(sampler2DArrayShadow, vec4, vec2, vec2, const ivec2)");
    T_SIG("textureProjGradOffset", "vec4 textureProjGradOffset(sampler3D, vec4, vec3, vec3, const ivec3)");
    T_SIG("textureSize", "ivec2 textureSize(sampler2D, int)");
    T_SIG("textureSize", "ivec2 textureSize(samplerCube, int)");
    T_SIG("textureSize", "ivec3 textureSize(samplerCubeArrayShadow, int)");
    T_SIG("textureSize", "int textureSize(samplerBuffer)");
    T_SIG("textureSize", "ivec2 textureSize(sampler2DMS)");
    T_SIG("textureQueryLevels", "int textureQueryLevels(sampler2DArray)");
    T_EQ_INT(sig_stages("textureQueryLod", "vec2 textureQueryLod(samplerCube, vec3)"), _SKCC_STAGE_BIT(_SKCC_STAGE_FS));
    T_SIG("textureSamples", "int textureSamples(isampler2DMS)");
    T_SIG("textureGather", "vec4 textureGather(sampler2D, vec2)");
    T_SIG("textureGather", "uvec4 textureGather(usampler2DArray, vec3, const int)");
    T_SIG("textureGather", "vec4 textureGather(samplerCubeArrayShadow, vec4, float)");
    T_SIG("textureGatherOffset", "vec4 textureGatherOffset(sampler2D, vec2, ivec2, const int)");
    T_SIG("textureGatherOffsets", "vec4 textureGatherOffsets(sampler2D, vec2, const ivec2[4])");
    T_NO_SIG("textureGather", "vec4 textureGather(sampler3D, vec3)");
}

TEST(builtins_image) {
    builtins_init();
    T_SIG("imageLoad", "vec4 imageLoad(image2D, ivec2)");
    T_SIG("imageLoad", "vec4 imageLoad(imageCube, ivec3)");
    T_SIG("imageLoad", "ivec4 imageLoad(iimage2DMS, ivec2, int)");
    T_SIG("imageStore", "void imageStore(uimageCubeArray, ivec3, uvec4)");
    T_SIG("imageStore", "void imageStore(image2DMSArray, ivec3, int, vec4)");
    T_SIG("imageSize", "ivec2 imageSize(imageCube)");
    T_SIG("imageSize", "int imageSize(imageBuffer)");
    T_SIG("imageSamples", "int imageSamples(image2DMS)");
    T_SIG("imageAtomicAdd", "int imageAtomicAdd(iimage2D, ivec2, int)");
    T_NO_SIG("imageAtomicAdd", "float imageAtomicAdd(image2D, ivec2, float)");
    T_SIG("imageAtomicExchange", "float imageAtomicExchange(image2D, ivec2, float)");
    T_SIG("imageAtomicCompSwap", "uint imageAtomicCompSwap(uimage3D, ivec3, uint, uint)");
    T_EQ_INT(sig_stages("subpassLoad", "vec4 subpassLoad(subpassInput)"), _SKCC_STAGE_BIT(_SKCC_STAGE_FS));
    T_SIG("subpassLoad", "ivec4 subpassLoad(isubpassInputMS, int)");
}

TEST(builtins_vars) {
    builtins_init();
    _skcc_builtin_var_t v = _skcc_builtins_find_var(&bi, _SKCC_STR("gl_Position"), _SKCC_STAGE_VS);
    T_ASSERT(v.type);
    T_ASSERT(v.kind == _SKCC_BVAR_OUT);
    T_EQ_CSTR(_skcc_types_name(t_arena(), v.type), "vec4");
    T_ASSERT(!_skcc_builtins_find_var(&bi, _SKCC_STR("gl_Position"), _SKCC_STAGE_FS).type);
    T_ASSERT(!_skcc_builtins_find_var(&bi, _SKCC_STR("gl_VertexID"), _SKCC_STAGE_VS).type);
    v = _skcc_builtins_find_var(&bi, _SKCC_STR("gl_ClipDistance"), _SKCC_STAGE_FS);
    T_ASSERT(v.type);
    T_ASSERT(v.kind == _SKCC_BVAR_IN);
    T_EQ_CSTR(_skcc_types_name(t_arena(), v.type), "float[]");
    v = _skcc_builtins_find_var(&bi, _SKCC_STR("gl_SampleMask"), _SKCC_STAGE_FS);
    T_ASSERT(v.type);
    T_EQ_CSTR(_skcc_types_name(t_arena(), v.type), "int[1]");
    v = _skcc_builtins_find_var(&bi, _SKCC_STR("gl_GlobalInvocationID"), _SKCC_STAGE_CS);
    T_ASSERT(v.type);
    T_EQ_CSTR(_skcc_types_name(t_arena(), v.type), "uvec3");
    v = _skcc_builtins_find_var(&bi, _SKCC_STR("gl_MaxDrawBuffers"), _SKCC_STAGE_VS);
    T_ASSERT(v.type);
    T_ASSERT(v.kind == _SKCC_BVAR_CONST);
    T_EQ_INT(v.value->v[0].i, 32);
    v = _skcc_builtins_find_var(&bi, _SKCC_STR("gl_MaxComputeWorkGroupSize"), _SKCC_STAGE_CS);
    T_ASSERT(v.type);
    T_EQ_INT(v.value->v[2].i, 64);
    T_ASSERT(!_skcc_builtins_find_var(&bi, _SKCC_STR("gl_Foo"), _SKCC_STAGE_CS).type);
}

void suite_front_builtins(void) {
    RUN(builtins_names);
    RUN(builtins_generic);
    RUN(builtins_texture);
    RUN(builtins_image);
    RUN(builtins_vars);
}

// unity build: macros are local to this file
#undef T_SIG
#undef T_NO_SIG
