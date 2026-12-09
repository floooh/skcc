// LLM maintained
// WGSL backend tests, see doc/spec/07-backends.md.
#include "test.h"
#include "pipe.h"


#define W _SKCC_SLANG_WGSL
#define PROG_TAIL "@program p vs fs\n"
#define TRIVIAL_VS "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
#define TRIVIAL_FS "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"

static _skcc_str_t wgsl_gen(const char* src) {
    return pipe_run(&tp, src, _SKCC_SLANG_BIT(W), PIPE_BACKEND);
}

TEST(wgsl_texcube) {
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\n"
        "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
        "in vec4 pos;\nin vec4 color0;\nin vec2 texcoord0;\nout vec4 color;\nout vec2 uv;\n"
        "void main() { gl_Position = mvp * pos; color = color0; uv = texcoord0 * 5.0; }\n"
        "@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "in vec4 color;\nin vec2 uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(tex, smp), uv) * color; }\n"
        "@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "vs", "diagnostic(off, derivative_uniformity);\n");
    T_SRC_HAS(W, "vs", "struct vs_params {\n    mvp : mat4x4f,\n}\n");
    T_SRC_HAS(W, "vs", "@group(0) @binding(0) var<uniform> ");
    T_SRC_HAS(W, "vs", "struct skcc_in {\n    @location(0) pos : vec4f,\n    @location(1) color0 : vec4f,\n    @location(2) texcoord0 : vec2f,\n}\n");
    T_SRC_HAS(W, "vs", "struct skcc_out {\n    @location(0) color : vec4f,\n    @location(1) uv : vec2f,\n    @builtin(position) gl_Position : vec4f,\n}\n");
    T_SRC_HAS(W, "vs", "@vertex\nfn main(stage_in : skcc_in) -> skcc_out\n{\n    var stage_out : skcc_out;\n");
    T_SRC_HAS(W, "vs", ".mvp * stage_in.pos;\n");
    T_SRC_HAS(W, "vs", "stage_in.texcoord0 * 5.0f;\n");
    T_SRC_HAS(W, "vs", "    return stage_out;\n}\n");
    T_SRC_HAS(W, "fs", "@group(1) @binding(0) var tex : texture_2d<f32>;\n");
    T_SRC_HAS(W, "fs", "@group(1) @binding(32) var smp : sampler;\n");
    T_SRC_HAS(W, "fs", "textureSample(tex, smp, stage_in.uv) * stage_in.color;\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_operators) {
    T_EQ_CSTR(wgsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(binding=0) uniform params { ivec4 iv; vec4 fv; };\nout vec4 c;\n"
        "void main() {\n"
        "    uint u = uint(iv.x);\n"
        "    int i = iv.y;\n"
        "    int a = (i << iv.z) + (i >> 2) + int(u >> uint(iv.w)) + ((i & 3) | (iv.z ^ 5));\n"
        "    uint b = (u << 3) + (u & 7u) * 2u - uint(-i);\n"
        "    bvec4 lt = lessThan(fv, vec4(0.5));\n"
        "    bool l = (fv.x > 0.0 && fv.y > 0.0) || fv.z > 0.0;\n"
        "    bvec4 m = bvec4(lt.x && lt.y, lt.z || lt.w, !lt.x, isnan(fv.x));\n"
        "    c = vec4(float(a), float(b), l ? 1.0 : 0.0, float(any(m)));\n"
        "    c += mix(fv, -fv, lt) + vec4(isinf(fv)) + mod(fv, vec4(2.0));\n"
        "    c.x += float(-u + uint(i % 3) + u / 2u);\n"
        "}\n"
        "@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "select(");
    T_SRC_HAS(W, "fs", "bitcast<vec4u>(");
    T_SRC_HAS(W, "fs", "0u - ");
    T_SRC_HAS(W, "fs", " >> 2u");
    T_SRC_HAS_NOT(W, "fs", " ? ");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_storage_and_atomics) {
    T_EQ_CSTR(wgsl_gen(
        "@cs cs\n"
        "layout(local_size_x=64) in;\n"
        "struct particle { vec3 pos; float size; uint count; int flags; };\n"
        "layout(binding=0) readonly buffer in_buf { particle prt_in[]; };\n"
        "layout(binding=1) buffer out_buf { particle prt_out[]; };\n"
        "shared uint counter;\n"
        "shared float tmp[64];\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    tmp[gl_LocalInvocationIndex] = prt_in[i].size;\n"
        "    if (gl_LocalInvocationIndex == 0u) { atomicExchange(counter, 0u); }\n"
        "    barrier();\n"
        "    prt_out[i].pos = prt_in[i].pos + vec3(tmp[63u - gl_LocalInvocationIndex]);\n"
        "    prt_out[i].size = float(prt_in.length());\n"
        "    atomicAdd(prt_out[0].count, 1u);\n"
        "    atomicCompSwap(prt_out[1].count, 2u, 3u);\n"
        "    atomicMax(prt_out[2].flags, int(i));\n"
        "    atomicAdd(counter, i);\n"
        "    prt_out[3].count = 7u;\n"
        "}\n"
        "@end\n"
        "@program p cs\n"), "");
    T_SRC_HAS(W, "cs", "struct particle {\n    pos : vec3f,\n    size : f32,\n    count : atomic<u32>,\n    flags : atomic<i32>,\n}\n");
    T_SRC_HAS(W, "cs", "var<storage, read> ");
    T_SRC_HAS(W, "cs", "var<storage, read_write> ");
    T_SRC_HAS(W, "cs", "var<workgroup> counter : atomic<u32>;\n");
    T_SRC_HAS(W, "cs", "var<workgroup> tmp : array<f32, 64>;\n");
    T_SRC_HAS(W, "cs", "@compute @workgroup_size(64, 1, 1)\n");
    T_SRC_HAS(W, "cs", "@builtin(global_invocation_id) gl_GlobalInvocationID : vec3u,\n");
    T_SRC_HAS(W, "cs", "workgroupBarrier();\n");
    T_SRC_HAS(W, "cs", "arrayLength(&");
    T_SRC_HAS(W, "cs", "atomicAdd(&");
    T_SRC_HAS(W, "cs", "atomicCompareExchangeWeak(&");
    T_SRC_HAS(W, "cs", "atomicStore(&");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_arrays_and_structs) {
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\n"
        "struct s_t { float a[3]; vec2 b; };\n"
        "const vec2 pos[3] = vec2[](vec2(0.0, 0.5), vec2(0.5, -0.5), vec2(-0.5, -0.5));\n"
        "void main() {\n"
        "    vec2 p[3] = pos;\n"
        "    p[1].x += 0.1;\n"
        "    s_t s = s_t(float[](1.0, 2.0, 3.0), p[gl_VertexIndex % 3]);\n"
        "    s_t t = (gl_VertexIndex > 1) ? s : s_t(float[](0.0, 0.0, 0.0), vec2(0.0));\n"
        "    vec2 f; vec2 w = modf(t.b, f);\n"
        "    ivec2 e; vec2 fr = frexp(w + f, e);\n"
        "    gl_Position = vec4(fr * vec2(e), pos[gl_InstanceIndex % 3].x + t.a[gl_VertexIndex % 3], 1.0);\n"
        "}\n"
        "@end\n" TRIVIAL_FS PROG_TAIL), "");
    T_SRC_HAS(W, "vs", "const ");
    T_SRC_HAS(W, "vs", " : array<vec2f, 3> = array<vec2f, 3>(vec2f(0.0f, 0.5f), vec2f(0.5f, -0.5f), vec2f(-0.5f, -0.5f));\n");
    T_SRC_HAS(W, "vs", "@builtin(vertex_index) gl_VertexIndex : u32,\n");
    T_SRC_HAS(W, "vs", "i32(stage_in.gl_VertexIndex)");
    T_SRC_HAS(W, "vs", "modf(");
    T_SRC_HAS(W, "vs", "frexp(");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_fragment_io) {
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\nflat out int id;\nnoperspective out vec2 uv;\nout uvec2 ids;\n"
        "void main() { gl_Position = vec4(0.0); gl_PointSize = 2.0; id = gl_InstanceIndex; uv = vec2(0.0); ids = uvec2(1u); }\n@end\n"
        "@fs fs\nflat in int id;\nnoperspective in vec2 uv;\nflat in uvec2 ids;\nout vec4 c;\n"
        "void main() {\n"
        "    if (!gl_FrontFacing) { discard; }\n"
        "    c = gl_FragCoord * float(gl_SampleMaskIn[0] + id + int(ids.y)) + vec4(uv, 0.0, 0.0);\n"
        "    gl_SampleMask[0] = 1; gl_FragDepth = 0.5;\n"
        "}\n"
        "@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "vs", "@location(0) @interpolate(flat) id : i32,\n");
    T_SRC_HAS(W, "vs", "@location(1) @interpolate(linear) uv : vec2f,\n");
    T_SRC_HAS(W, "vs", "@location(2) @interpolate(flat) ids : vec2u,\n");
    T_SRC_HAS_NOT(W, "vs", "gl_PointSize");
    T_SRC_HAS(W, "fs", "@location(0) @interpolate(flat) id : i32,\n");
    T_SRC_HAS(W, "fs", "@builtin(position) gl_FragCoord : vec4f,\n");
    T_SRC_HAS(W, "fs", "@builtin(front_facing) gl_FrontFacing : bool,\n");
    T_SRC_HAS(W, "fs", "@builtin(sample_mask) gl_SampleMaskIn : u32,\n");
    T_SRC_HAS(W, "fs", "@builtin(sample_mask) gl_SampleMask : u32,\n");
    T_SRC_HAS(W, "fs", "@builtin(frag_depth) gl_FragDepth : f32,\n");
    T_SRC_HAS(W, "fs", "var gl_SampleMaskIn = array<i32, 1>(bitcast<i32>(stage_in.gl_SampleMaskIn));\n");
    T_SRC_HAS(W, "fs", "discard;\n");
    T_SRC_HAS(W, "fs", "stage_out.gl_SampleMask = u32(gl_SampleMask[0]);\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_textures) {
    T_EQ_CSTR(wgsl_gen(
        TRIVIAL_VS
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "layout(binding=1) uniform texture2D img;\nlayout(binding=1) uniform sampler pnt;\n"
        "layout(binding=2) uniform texture2DArray arr;\n"
        "layout(binding=3) uniform texture3D vol;\n"
        "layout(binding=4) uniform utexture2D ui;\n"
        "out vec4 c;\n"
        "void main() {\n"
        "    float s = texture(sampler2DShadow(tex, smp), vec3(0.5, 0.5, 0.25));\n"
        "    ivec2 sz = textureSize(sampler2D(img, pnt), 0);\n"
        "    ivec3 asz = textureSize(sampler2DArray(arr, pnt), 1);\n"
        "    c = vec4(s) + texelFetch(sampler2D(img, pnt), sz / 2, 0) + textureLod(sampler2D(img, pnt), vec2(0.5), 1.0);\n"
        "    c += texture(sampler2DArray(arr, pnt), vec3(0.5, 0.5, float(asz.z - 1))) + texture(sampler3D(vol, pnt), c.xyz, 0.5);\n"
        "    c += textureGather(sampler2D(img, pnt), vec2(0.5), 1) + textureGrad(sampler2D(img, pnt), vec2(0.5), vec2(0.1), vec2(0.1));\n"
        "    c += textureOffset(sampler2D(img, pnt), vec2(0.5), ivec2(1, 2)) + vec4(texelFetch(usampler2D(ui, pnt), ivec2(0), 0));\n"
        "    c += vec4(float(textureQueryLevels(sampler2D(img, pnt))));\n"
        "}\n"
        "@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "var tex : texture_depth_2d;\n");
    T_SRC_HAS(W, "fs", "var smp : sampler_comparison;\n");
    T_SRC_HAS(W, "fs", "var ui : texture_2d<u32>;\n");
    T_SRC_HAS(W, "fs", "textureSampleCompare(tex, smp, vec2f(0.5f, 0.5f), 0.25f)");
    T_SRC_HAS(W, "fs", "vec2i(textureDimensions(img, 0i))");
    T_SRC_HAS(W, "fs", "vec3i(vec2i(textureDimensions(arr, 1i)), i32(textureNumLayers(arr)))");
    T_SRC_HAS(W, "fs", "textureLoad(img, ");
    T_SRC_HAS(W, "fs", "textureSampleLevel(img, pnt, vec2f(0.5f, 0.5f), 1.0f)");
    T_SRC_HAS(W, "fs", "textureGather(1i, img, pnt, vec2f(0.5f, 0.5f))");
    T_SRC_HAS(W, "fs", "textureSampleGrad(img, pnt, ");
    T_SRC_HAS(W, "fs", "textureSample(img, pnt, vec2f(0.5f, 0.5f), vec2i(1i, 2i))");
    T_SRC_HAS(W, "fs", "textureSampleBias(vol, pnt, ");
    T_SRC_HAS(W, "fs", "i32(textureNumLevels(img))");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_storage_images) {
    T_EQ_CSTR(wgsl_gen(
        "@cs cs\n"
        "layout(local_size_x=8, local_size_y=8) in;\n"
        "layout(binding=0, r32f) uniform image2D src;\n"
        "layout(binding=1, rgba8) uniform writeonly image2D dst;\n"
        "layout(binding=2, rgba8) uniform image2D dst2;\n"
        "void main() {\n"
        "    ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
        "    imageStore(dst, p, imageLoad(src, imageSize(src) - p - 1));\n"
        "    imageStore(dst2, p, vec4(1.0));\n"
        "    imageStore(src, p, vec4(0.0));\n"
        "}\n"
        "@end\n"
        "@program p cs\n"), "");
    // read_write for an image with reads and writes (the sokol_gfx bind
    // group layout is read-write when not writeonly)
    T_SRC_HAS(W, "cs", "var src : texture_storage_2d<r32float, read_write>;\n");
    T_SRC_HAS(W, "cs", "var dst : texture_storage_2d<rgba8unorm, write>;\n");
    // write for an image without reads (writeonly in the reflection)
    T_SRC_HAS(W, "cs", "var dst2 : texture_storage_2d<rgba8unorm, write>;\n");
    T_SRC_HAS(W, "cs", "textureStore(dst, ");
    T_SRC_HAS(W, "cs", "textureLoad(src, ");
    T_SRC_HAS(W, "cs", "vec2i(textureDimensions(src))");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_functions) {
    T_EQ_CSTR(wgsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(binding=0) uniform params { ivec4 iv; vec4 fv; };\nout vec4 c;\n"
        "void main() {\n"
        "    uvec4 uv = uvec4(iv);\n"
        "    ivec4 a = findLSB(iv) + findMSB(iv) + findMSB(uv) + findLSB(uv) + sign(iv) + bitCount(iv) + bitCount(uv);\n"
        "    ivec4 b = bitfieldExtract(iv, 1, 3) + bitfieldInsert(iv, iv.wzyx, 2, 4) + ivec4(bitfieldReverse(uv));\n"
        "    uint pk = packUnorm4x8(fv) + packSnorm2x16(fv.xy) + packHalf2x16(fv.zw);\n"
        "    vec4 f = unpackUnorm4x8(pk) + vec4(unpackHalf2x16(pk), unpackSnorm2x16(pk));\n"
        "    f += radians(fv) + degrees(fv) + roundEven(fv) + inversesqrt(fv) + fract(fv) + faceforward(fv, fv, fv);\n"
        "    f += vec4(outerProduct(fv.xy, fv.zw)[1], 0.0, 0.0) + vec4(intBitsToFloat(a.x), uintBitsToFloat(uv.y), float(b.z), 0.0);\n"
        "    f += dFdx(fv) + dFdyFine(fv) + fwidth(fv) + atan(fv, fv.yzwx);\n"
        "    switch (iv.x) { case 1: f.x += 1.0; case 2: f.y += 1.0; break; case -3: f.z = 0.0; break; default: f.w = 2.0; }\n"
        "    c = f;\n"
        "}\n"
        "@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "firstTrailingBit(");
    T_SRC_HAS(W, "fs", "firstLeadingBit(");
    T_SRC_HAS(W, "fs", "countOneBits(");
    T_SRC_HAS(W, "fs", "extractBits(");
    T_SRC_HAS(W, "fs", "insertBits(");
    T_SRC_HAS(W, "fs", "reverseBits(");
    T_SRC_HAS(W, "fs", "pack4x8unorm(");
    T_SRC_HAS(W, "fs", "pack2x16float(");
    T_SRC_HAS(W, "fs", "inverseSqrt(");
    T_SRC_HAS(W, "fs", "faceForward(");
    T_SRC_HAS(W, "fs", "dpdyFine(");
    T_SRC_HAS(W, "fs", "atan2(");
    T_SRC_HAS(W, "fs", "default");
    T_ASSERT(pipe_src_valid(&tp));
    T_ASSERT(pipe_has(wgsl_gen(
        TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { mat4 m; };\nout vec4 c;\nvoid main() { c = inverse(m)[0]; }\n@end\n" PROG_TAIL),
        "inverse is not supported by wgsl"));
}

TEST(wgsl_dual_source) {
    T_EQ_CSTR(wgsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(location=0, index=0) out vec4 c0;\nlayout(location=0, index=1) out vec4 c1;\n"
        "void main() { c0 = vec4(1.0); c1 = vec4(0.5); }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "enable dual_source_blending;\n");
    T_SRC_HAS(W, "fs", "    @location(0) @blend_src(0) c0 : vec4f,\n    @location(0) @blend_src(1) c1 : vec4f,\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_dual_source_implicit_index) {
    // no explicit index 0: both outputs still need @blend_src
    T_EQ_CSTR(wgsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(location=0) out vec4 c0;\nlayout(location=0, index=1) out vec4 c1;\n"
        "void main() { c0 = vec4(1.0); c1 = vec4(0.5); }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "    @location(0) @blend_src(0) c0 : vec4f,\n    @location(0) @blend_src(1) c1 : vec4f,\n");
    T_ASSERT(pipe_src_valid(&tp));
    // index 0 alone is no dual-source blending
    T_EQ_CSTR(wgsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(location=0, index=0) out vec4 c0;\nvoid main() { c0 = vec4(1.0); }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS_NOT(W, "fs", "dual_source_blending");
    T_SRC_HAS_NOT(W, "fs", "@blend_src");
}

TEST(wgsl_discard_return) {
    T_EQ_CSTR(wgsl_gen(TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { vec4 v; };\nout vec4 c;\n"
        "void main() { if (v.x > 0.5) { c = v; return; } discard; }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "discard;\n    return stage_out;\n}\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_io_matrix_array) {
    // sokol-shdc flattens array and matrix varyings, skcc does not; matrix
    // vertex inputs are an error of spirv/reflect for all targets
    T_EQ_CSTR(wgsl_gen("@vs vs\nin vec4 position;\nin mat4 inst_xform;\nvoid main() { gl_Position = inst_xform * position; }\n@end\n" TRIVIAL_FS PROG_TAIL),
        "vertex input 'inst_xform': arrays and matrices are not supported as vertex attributes");
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\nin vec4 position;\nout mat2 vm;\nvoid main() { gl_Position = position; vm = mat2(position); }\n@end\n"
        "@fs fs\nin mat2 vm;\nout vec4 c;\nvoid main() { c = vec4(vm[0], vm[1]); }\n@end\n" PROG_TAIL),
        "a matrix or array varying is not supported by wgsl");
}

TEST(wgsl_depth_textures) {
    // non-comparison lookups of depth textures return a scalar, the GLSL result is a vec4
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\nin vec4 position;\nout vec2 uv;\nvoid main() { gl_Position = position; uv = position.xy; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D dtex;\nlayout(binding=0) uniform sampler smp;\nlayout(binding=1) uniform sampler cmp;\n"
        "in vec2 uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(dtex, smp), uv) + textureLod(sampler2D(dtex, smp), uv, 0.0) + texelFetch(sampler2D(dtex, smp), ivec2(uv), 0)\n"
        "    + textureGather(sampler2D(dtex, smp), uv) + texture(sampler2DShadow(dtex, cmp), vec3(uv, 0.5)); }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "var dtex : texture_depth_2d;");
    T_SRC_HAS(W, "fs", "vec4f(textureSample(dtex, smp, stage_in.uv), 0.0f, 0.0f, 0.0f)");
    T_SRC_HAS(W, "fs", "vec4f(textureSampleLevel(dtex, smp, stage_in.uv, 0i), 0.0f, 0.0f, 0.0f)");
    T_SRC_HAS(W, "fs", "vec4f(textureLoad(dtex, vec2i(stage_in.uv), 0i), 0.0f, 0.0f, 0.0f)");
    T_SRC_HAS(W, "fs", "textureGather(dtex, smp, stage_in.uv)");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_shadow_lookups) {
    // WGSL compare lookups have no bias, gradient or LOD other than 0
    const char* src =
        "@vs vs\nin vec4 position;\nout vec2 uv;\nvoid main() { gl_Position = position; uv = position.xy; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D dtex;\nlayout(binding=0) uniform sampler cmp;\nin vec2 uv;\nout vec4 frag_color;\n"
        "void main() { float s = textureLod(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), 0.0);\n%s    frag_color = vec4(s); }\n@end\n" PROG_TAIL;
    T_EQ_CSTR(wgsl_gen(_skcc_str_fmt(t_arena(), src, "").ptr), "");
    T_SRC_HAS(W, "fs", "textureSampleCompareLevel(dtex, cmp, _");
    T_ASSERT(pipe_src_valid(&tp));
    T_EQ_CSTR(wgsl_gen(_skcc_str_fmt(t_arena(), src, "    s += textureGrad(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), vec2(0.1), vec2(0.2));\n").ptr),
        "a shadow texture lookup with gradients is not supported by wgsl");
    T_EQ_CSTR(wgsl_gen(_skcc_str_fmt(t_arena(), src, "    s += texture(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), 1.0);\n").ptr),
        "a shadow texture lookup with a bias is not supported by wgsl");
    T_EQ_CSTR(wgsl_gen(_skcc_str_fmt(t_arena(), src, "    s += textureLod(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), 1.0);\n").ptr),
        "a shadow texture lookup with a LOD other than 0 is not supported by wgsl");
    T_EQ_CSTR(wgsl_gen(_skcc_str_fmt(t_arena(), src, "    s += textureLod(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), uv.x);\n").ptr),
        "a shadow texture lookup with a LOD other than 0 is not supported by wgsl");
}

TEST(wgsl_scalar_geometric) {
    // WGSL has no normalize, reflect, refract and faceforward on scalars
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\n"
        "void main() { float x = position.x, y = position.y, z = position.z;\n"
        "    col = vec4(length(x) + distance(x, y) + normalize(x), reflect(x, y), refract(x, y, z), faceforward(x, y, z)); gl_Position = position; }\n@end\n"
        "@fs fs\nin vec4 col;\nout vec4 frag_color;\nvoid main() { frag_color = col; }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "vs", "length(_");
    T_SRC_HAS(W, "vs", "sign(_");
    T_SRC_HAS(W, "vs", "select(");
    T_SRC_HAS_NOT(W, "vs", "normalize(");
    T_SRC_HAS_NOT(W, "vs", "reflect(");
    T_SRC_HAS_NOT(W, "vs", "refract(");
    T_SRC_HAS_NOT(W, "vs", "faceForward(");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(wgsl_float_constants) {
    // FLT_MAX: the shortest decimal form rounds to infinity in Tint
    T_EQ_CSTR(wgsl_gen(TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { vec4 v; };\nout vec4 c;\n"
        "void main() { c = v * 3.4028234664e+38 - v * -3.4028234664e+38; }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", " * 0x1.fffffep+127f");
    T_SRC_HAS(W, "fs", " * -0x1.fffffep+127f");
    T_ASSERT(pipe_src_valid(&tp));
    // WGSL has no infinity and NaN
    T_EQ_CSTR(wgsl_gen(TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { vec4 v; };\nout vec4 c;\n"
        "void main() { c = v * uintBitsToFloat(0x7F800000u); }\n@end\n" PROG_TAIL), "an infinity or NaN constant is not supported by wgsl");
}

TEST(wgsl_reserved_names) {
    // address spaces, access modes, texel formats and '_' as variable and resource names
    T_EQ_CSTR(wgsl_gen(
        "@vs vs\nin vec4 position;\nout vec2 uv;\nvoid main() { gl_Position = position; uv = position.xy; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D target;\nlayout(binding=0) uniform sampler type;\n"
        "layout(binding=0) uniform fs_params { vec4 tint; int k; } read;\nin vec2 uv;\nout vec4 frag_color;\n"
        "float storage;\nfloat rgba8unorm;\n"
        "void main() { float _ = 0.0; storage = uv.x; rgba8unorm = uv.y;\n"
        "    for (int i = 0; i < read.k; i++) { _ += storage * rgba8unorm; }\n"
        "    frag_color = texture(sampler2D(target, type), uv) * read.tint * _; }\n@end\n" PROG_TAIL), "");
    T_SRC_HAS(W, "fs", "var<uniform> read_ : fs_params;");
    T_SRC_HAS(W, "fs", "var target_ : texture_2d<f32>;");
    T_SRC_HAS(W, "fs", "var type_ : sampler;");
    T_SRC_HAS(W, "fs", "var<private> storage_ : f32;");
    T_SRC_HAS(W, "fs", "var<private> rgba8unorm_ : f32;");
    T_SRC_HAS_NOT(W, "fs", " _ ");
    T_ASSERT(pipe_src_valid(&tp));
}

void suite_back_wgsl(void) {
    RUN(wgsl_texcube);
    RUN(wgsl_operators);
    RUN(wgsl_storage_and_atomics);
    RUN(wgsl_arrays_and_structs);
    RUN(wgsl_fragment_io);
    RUN(wgsl_textures);
    RUN(wgsl_storage_images);
    RUN(wgsl_functions);
    RUN(wgsl_dual_source);
    RUN(wgsl_dual_source_implicit_index);
    RUN(wgsl_discard_return);
    RUN(wgsl_io_matrix_array);
    RUN(wgsl_depth_textures);
    RUN(wgsl_shadow_lookups);
    RUN(wgsl_scalar_geometric);
    RUN(wgsl_float_constants);
    RUN(wgsl_reserved_names);
}

// unity build: macros are local to this file
#undef W
#undef PROG_TAIL
#undef TRIVIAL_VS
#undef TRIVIAL_FS
