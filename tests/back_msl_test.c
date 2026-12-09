// LLM maintained
// MSL backend tests, see doc/spec/07-backends.md.
#include "test.h"
#include "pipe.h"


#define MAC _SKCC_SLANG_METAL_MACOS
#define IOS _SKCC_SLANG_METAL_IOS
#define PROG_TAIL "@program p vs fs\n"
#define TRIVIAL_VS "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
#define TRIVIAL_FS "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"

static _skcc_str_t msl_gen(const char* src, uint32_t slangs) {
    return pipe_run(&tp, src, slangs, PIPE_BACKEND);
}

TEST(msl_texcube) {
    T_EQ_CSTR(msl_gen(
        "@vs vs\n"
        "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
        "in vec4 pos;\nin vec4 color0;\nin vec2 texcoord0;\nout vec4 color;\nout vec2 uv;\n"
        "void main() { gl_Position = mvp * pos; color = color0; uv = texcoord0 * 5.0; }\n"
        "@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "in vec4 color;\nin vec2 uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(tex, smp), uv) * color; }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC) | _SKCC_SLANG_BIT(IOS)), "");
    T_SRC_HAS(MAC, "vs", "#include <metal_stdlib>\n#include <simd/simd.h>\n\nusing namespace metal;\n");
    T_SRC_HAS(MAC, "vs", "struct vs_params\n{\n    float4x4 mvp;\n};\n");
    T_SRC_HAS(MAC, "vs", "    float4 color [[user(locn0)]];\n    float2 uv [[user(locn1)]];\n    float4 gl_Position [[position]];\n");
    T_SRC_HAS(MAC, "vs", "    float4 pos [[attribute(0)]];\n    float4 color0 [[attribute(1)]];\n    float2 texcoord0 [[attribute(2)]];\n");
    T_SRC_HAS(MAC, "vs", "vertex main0_out main0(main0_in in [[stage_in]], constant vs_params& ");
    T_SRC_HAS(MAC, "vs", " [[buffer(0)]])\n{\n    main0_out out = {};\n");
    T_SRC_HAS(MAC, "vs", ".mvp * in.pos;\n");
    T_SRC_HAS(MAC, "vs", "    return out;\n}\n");
    T_SRC_HAS(MAC, "fs", "    float4 frag_color [[color(0)]];\n");
    T_SRC_HAS(MAC, "fs", "fragment main0_out main0(main0_in in [[stage_in]], texture2d<float> tex [[texture(0)]], sampler smp [[sampler(0)]])\n");
    T_SRC_HAS(MAC, "fs", "out.frag_color = tex.sample(smp, in.uv) * in.color;\n");
    T_SRC_HAS(IOS, "fs", "tex.sample(smp, in.uv)");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_packed_layout) {
    // std140 offsets: a 0, b 16 (packed, c follows at 28), c 28, d 32, e 48
    T_EQ_CSTR(msl_gen(
        "@vs vs\n"
        "layout(binding=1) uniform params { float a; vec3 b; float c; vec2 d; vec4 e[2]; };\n"
        "void main() { gl_Position = vec4(b, a + c) + vec4(d, d) + e[1] + vec4(b.y); }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "vs", "struct params\n{\n    float a;\n    char _pad1[12];\n    packed_float3 b;\n    float c;\n    float2 d;\n"
                         "    float4 e[2];\n};\n");
    T_SRC_HAS(MAC, "vs", "float3(");
    T_SRC_HAS(MAC, "vs", ".b[1]");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_storage_buffers) {
    T_EQ_CSTR(msl_gen(
        "@cs cs\n"
        "layout(local_size_x=64) in;\n"
        "struct particle { vec3 pos; float size; uint count; };\n"
        "layout(binding=0) readonly buffer in_buf { particle prt_in[]; };\n"
        "layout(binding=1) buffer out_buf { particle prt_out[]; };\n"
        "shared float tmp[64];\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    tmp[gl_LocalInvocationIndex] = prt_in[i].size;\n"
        "    barrier();\n"
        "    particle q = prt_in[i];\n"
        "    q.pos += vec3(tmp[63 - gl_LocalInvocationIndex]);\n"
        "    prt_out[i] = q;\n"
        "    prt_out[i].pos.y = 1.0;\n"
        "    atomicAdd(prt_out[0].count, 1u);\n"
        "    atomicCompSwap(prt_out[1].count, 2u, 3u);\n"
        "}\n"
        "@end\n"
        "@program p cs\n", _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "cs", "struct particle\n{\n    packed_float3 pos;\n    float size;\n    uint count;\n    char _pad3[12];\n};\n");
    T_SRC_HAS(MAC, "cs", "const device in_buf& ");
    T_SRC_HAS(MAC, "cs", " device out_buf& ");
    T_SRC_HAS(MAC, "cs", "    particle prt_in[1];\n");
    T_SRC_HAS(MAC, "cs", "kernel void main0(");
    T_SRC_HAS(MAC, "cs", "uint3 gl_GlobalInvocationID [[thread_position_in_grid]]");
    T_SRC_HAS(MAC, "cs", "uint gl_LocalInvocationIndex [[thread_index_in_threadgroup]]");
    T_SRC_HAS(MAC, "cs", "    threadgroup float tmp[64];\n");
    T_SRC_HAS(MAC, "cs", "threadgroup_barrier(mem_flags::mem_threadgroup);\n");
    T_SRC_HAS(MAC, "cs", ".pos[1] = 1.0;\n");
    T_SRC_HAS(MAC, "cs", "atomic_fetch_add_explicit((device atomic_uint*)&");
    T_SRC_HAS(MAC, "cs", "atomic_compare_exchange_weak_explicit((device atomic_uint*)&");
    T_ASSERT(pipe_src_valid(&tp));
    // no buffer sizes in MSL
    T_ASSERT(pipe_has(msl_gen(
        "@cs cs\nlayout(local_size_x=64) in;\nstruct s_t { float v; };\nlayout(binding=0) buffer b { s_t f[]; };\n"
        "void main() { f[0].v = float(f.length()); }\n@end\n@program p cs\n", _SKCC_SLANG_BIT(MAC)),
        "the length of storage buffer arrays is not supported by metal_macos"));
}

TEST(msl_array_copy) {
    T_EQ_CSTR(msl_gen(
        "@vs vs\n"
        "const vec2 pos[3] = vec2[](vec2(0.0, 0.5), vec2(0.5, -0.5), vec2(-0.5, -0.5));\n"
        "void main() { vec2 p[3] = pos; p[1].x += 0.1; gl_Position = vec4(p[gl_VertexIndex % 3], 0.0, 1.0); }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "vs", "constant float2 ");
    T_SRC_HAS(MAC, "vs", "[3] = { float2(0.0, 0.5), float2(0.5, -0.5), float2(-0.5, -0.5) };\n");
    T_SRC_HAS(MAC, "vs", "for (int _i0 = 0; _i0 < 3; _i0++) { ");
    T_SRC_HAS(MAC, "vs", "uint gl_VertexIndex [[vertex_id]]");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_fragment_builtins) {
    T_EQ_CSTR(msl_gen(
        "@vs vs\nflat out int id;\nnoperspective out vec2 uv;\n"
        "void main() { gl_Position = vec4(0.0); id = gl_InstanceIndex; uv = vec2(0.0); }\n@end\n"
        "@fs fs\nflat in int id;\nnoperspective in vec2 uv;\nout vec4 c;\n"
        "void main() {\n"
        "    if (!gl_FrontFacing) { discard; }\n"
        "    c = gl_FragCoord * float(gl_SampleMaskIn[0] + id) + vec4(uv, 0.0, 0.0);\n"
        "    gl_SampleMask[0] = 1; gl_FragDepth = 0.5;\n"
        "}\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "vs", "uint gl_InstanceIndex [[instance_id]]");
    T_SRC_HAS(MAC, "vs", "    int id [[user(locn0)]];\n");
    T_SRC_HAS(MAC, "fs", "    int id [[user(locn0), flat]];\n");
    T_SRC_HAS(MAC, "fs", "    float2 uv [[user(locn1), center_no_perspective]];\n");
    T_SRC_HAS(MAC, "fs", "    uint gl_SampleMask [[sample_mask]];\n");
    T_SRC_HAS(MAC, "fs", "    float gl_FragDepth [[depth(any)]];\n");
    T_SRC_HAS(MAC, "fs", "float4 gl_FragCoord [[position]]");
    T_SRC_HAS(MAC, "fs", "bool gl_FrontFacing [[front_facing]]");
    T_SRC_HAS(MAC, "fs", "uint gl_SampleMaskIn_param [[sample_mask]]");
    T_SRC_HAS(MAC, "fs", "int gl_SampleMaskIn[1] = { int(gl_SampleMaskIn_param) };\n");
    T_SRC_HAS(MAC, "fs", "discard_fragment();\n");
    T_SRC_HAS(MAC, "fs", "out.gl_SampleMask = uint(gl_SampleMask[0]);\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_vertex_options) {
    T_EQ_CSTR(msl_gen(
        "@vs vs\n@msl_options flip_vert_y fixup_clipspace\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "vs", "out.gl_Position.z = (out.gl_Position.z + out.gl_Position.w) * 0.5;\n");
    T_SRC_HAS(MAC, "vs", "out.gl_Position.y = -out.gl_Position.y;\n    return out;\n");
}

TEST(msl_textures) {
    T_EQ_CSTR(msl_gen(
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
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC) | _SKCC_SLANG_BIT(IOS)), "");
    T_SRC_HAS(MAC, "fs", "depth2d<float> tex [[texture(0)]]");
    T_SRC_HAS(MAC, "fs", "texture2d_array<float> arr [[texture(2)]]");
    T_SRC_HAS(MAC, "fs", "texture2d<uint> ui [[texture(4)]]");
    T_SRC_HAS(MAC, "fs", "tex.sample_compare(smp, float2(0.5, 0.5), 0.25)");
    T_SRC_HAS(MAC, "fs", "int2(img.get_width(0u), img.get_height(0u))");
    T_SRC_HAS(MAC, "fs", "int3(arr.get_width(1u), arr.get_height(1u), arr.get_array_size())");
    T_SRC_HAS(MAC, "fs", "img.read(uint2(");
    T_SRC_HAS(MAC, "fs", "img.sample(pnt, float2(0.5, 0.5), level(1.0))");
    T_SRC_HAS(MAC, "fs", "img.gather(pnt, float2(0.5, 0.5), int2(0), component::y)");
    T_SRC_HAS(MAC, "fs", "img.sample(pnt, float2(0.5, 0.5), gradient2d(float2(0.1, 0.1), float2(0.1, 0.1)))");
    T_SRC_HAS(MAC, "fs", "img.sample(pnt, float2(0.5, 0.5), int2(1, 2))");
    T_SRC_HAS(MAC, "fs", "vol.sample(pnt, ");
    T_SRC_HAS(MAC, "fs", ", bias(0.5))");
    T_SRC_HAS(MAC, "fs", "int(img.get_num_mip_levels())");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_storage_images) {
    T_EQ_CSTR(msl_gen(
        "@cs cs\n"
        "layout(local_size_x=8, local_size_y=8) in;\n"
        "layout(binding=0, r32f) uniform image2D src;\n"
        "layout(binding=1, rgba8) uniform writeonly image2D dst;\n"
        "layout(binding=2, rgba8) uniform image2D dst2;\n"
        "layout(binding=3, r32f) uniform image2D rw;\n"
        "void main() {\n"
        "    ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
        "    imageStore(dst, p, imageLoad(src, imageSize(src) - p - 1));\n"
        "    imageStore(src, p, vec4(0.0));\n"
        "    imageStore(dst2, p, vec4(1.0));\n"
        "    imageStore(rw, p, imageLoad(rw, p + 1));\n"
        "}\n"
        "@end\n"
        "@program p cs\n", _SKCC_SLANG_BIT(MAC)), "");
    // access::write for an image without reads
    T_SRC_HAS(MAC, "cs", "texture2d<float, access::read_write> src [[texture(0)]]");
    T_SRC_HAS(MAC, "cs", "texture2d<float, access::write> dst [[texture(1)]]");
    T_SRC_HAS(MAC, "cs", "texture2d<float, access::write> dst2 [[texture(2)]]");
    T_SRC_HAS(MAC, "cs", "texture2d<float, access::read_write> rw [[texture(3)]]");
    T_SRC_HAS(MAC, "cs", "dst.write(src.read(uint2(");
    T_SRC_HAS(MAC, "cs", "int2(src.get_width(), src.get_height())");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_functions) {
    T_EQ_CSTR(msl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(binding=0) uniform params { ivec4 iv; vec4 fv; };\nout vec4 c;\n"
        "void main() {\n"
        "    uvec4 uv = uvec4(iv);\n"
        "    ivec4 a = findLSB(iv) + findMSB(iv) + ivec4(findMSB(uv)) + sign(iv) + bitCount(iv);\n"
        "    ivec4 b = bitfieldExtract(iv, 1, 3) + bitfieldInsert(iv, iv.wzyx, 2, 4) + ivec4(bitfieldReverse(uv));\n"
        "    uint pk = packUnorm4x8(fv) + packSnorm2x16(fv.xy) + packHalf2x16(fv.zw);\n"
        "    vec4 f = unpackUnorm4x8(pk) + vec4(unpackHalf2x16(pk), unpackSnorm2x16(pk));\n"
        "    f += radians(fv) + degrees(fv) + mod(fv, vec4(2.0)) + roundEven(fv) + inversesqrt(fv) + fract(fv);\n"
        "    f += mix(fv, fv.wzyx, lessThan(fv, vec4(0.5))) + vec4(outerProduct(fv.xy, fv.zw)[1], 0.0, 0.0);\n"
        "    f += vec4(intBitsToFloat(a.x), uintBitsToFloat(uv.y), float(b.z >> 1), float(uv.w >> 2u));\n"
        "    f += dFdx(fv) + dFdyFine(fv) + fwidth(fv) + atan(fv, fv.yzwx);\n"
        "    c = f;\n"
        "}\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "fs", "select(int4(ctz(");
    T_SRC_HAS(MAC, "fs", "clz(");
    T_SRC_HAS(MAC, "fs", "popcount(");
    T_SRC_HAS(MAC, "fs", "extract_bits(");
    T_SRC_HAS(MAC, "fs", "insert_bits(");
    T_SRC_HAS(MAC, "fs", "reverse_bits(");
    T_SRC_HAS(MAC, "fs", "pack_float_to_unorm4x8(");
    T_SRC_HAS(MAC, "fs", "as_type<uint>(half2(");
    T_SRC_HAS(MAC, "fs", "rint(");
    T_SRC_HAS(MAC, "fs", "rsqrt(");
    T_SRC_HAS(MAC, "fs", "as_type<float>(");
    T_SRC_HAS(MAC, "fs", "dfdy(");
    T_SRC_HAS(MAC, "fs", "atan2(");
    T_ASSERT(pipe_src_valid(&tp));
    T_ASSERT(pipe_has(msl_gen(
        TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { mat4 m; };\nout vec4 c;\nvoid main() { c = inverse(m)[0]; }\n@end\n" PROG_TAIL,
        _SKCC_SLANG_BIT(MAC)), "inverse is not supported by metal_macos"));
}

TEST(msl_dual_source) {
    T_EQ_CSTR(msl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(location=0, index=0) out vec4 c0;\nlayout(location=0, index=1) out vec4 c1;\n"
        "void main() { c0 = vec4(1.0); c1 = vec4(0.5); }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC) | _SKCC_SLANG_BIT(IOS)), "");
    T_SRC_HAS(MAC, "fs", "    float4 c0 [[color(0)]];\n    float4 c1 [[color(0), index(1)]];\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_discard_return) {
    T_EQ_CSTR(msl_gen(TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { vec4 v; };\nout vec4 c;\n"
        "void main() { if (v.x > 0.5) { c = v; return; } discard; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "fs", "discard_fragment();\n    return out;\n}\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_io_matrix_array) {
    // sokol-shdc flattens array and matrix varyings, skcc does not; matrix
    // vertex inputs are an error of spirv/reflect for all targets
    const char* vs_in =
        "@vs vs\nin vec4 position;\nin mat4 inst_xform;\nvoid main() { gl_Position = inst_xform * position; }\n@end\n" TRIVIAL_FS PROG_TAIL;
    T_EQ_CSTR(msl_gen(vs_in, _SKCC_SLANG_BIT(MAC)), "vertex input 'inst_xform': arrays and matrices are not supported as vertex attributes");
    const char* varying =
        "@vs vs\nin vec4 position;\nout vec4 arr[2];\nvoid main() { gl_Position = position; arr[0] = position; arr[1] = position; }\n@end\n"
        "@fs fs\nin vec4 arr[2];\nout vec4 c;\nvoid main() { c = arr[0] + arr[1]; }\n@end\n" PROG_TAIL;
    T_EQ_CSTR(msl_gen(varying, _SKCC_SLANG_BIT(MAC)), "a matrix or array varying is not supported by metal_macos");
}

TEST(msl_depth_textures) {
    // non-comparison lookups of depth textures return a scalar, the GLSL result is a vec4
    T_EQ_CSTR(msl_gen(
        "@vs vs\nin vec4 position;\nout vec2 uv;\nvoid main() { gl_Position = position; uv = position.xy; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D dtex;\nlayout(binding=0) uniform sampler smp;\nlayout(binding=1) uniform sampler cmp;\n"
        "in vec2 uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(dtex, smp), uv) + textureLod(sampler2D(dtex, smp), uv, 0.0) + texelFetch(sampler2D(dtex, smp), ivec2(uv), 0)\n"
        "    + textureGather(sampler2D(dtex, smp), uv) + texture(sampler2DShadow(dtex, cmp), vec3(uv, 0.5)); }\n@end\n" PROG_TAIL,
        _SKCC_SLANG_BIT(MAC) | _SKCC_SLANG_BIT(IOS)), "");
    T_SRC_HAS(MAC, "fs", "depth2d<float> dtex [[texture(0)]]");
    T_SRC_HAS(MAC, "fs", "float4(dtex.sample(smp, in.uv))");
    T_SRC_HAS(MAC, "fs", "float4(dtex.sample(smp, in.uv, level(0.0)))");
    T_SRC_HAS(MAC, "fs", "float4(dtex.read(uint2(int2(in.uv)), 0u))");
    T_SRC_HAS(MAC, "fs", "dtex.gather(smp, in.uv, int2(0))");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_shadow_lookups) {
    // macOS MSL before 2.3: sample_compare takes no bias or gradient, only a literal level(0)
    const char* src =
        "@vs vs\nin vec4 position;\nout vec2 uv;\nvoid main() { gl_Position = position; uv = position.xy; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D dtex;\nlayout(binding=0) uniform sampler cmp;\nin vec2 uv;\nout vec4 frag_color;\n"
        "void main() { float s = textureLod(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), 0.0);\n%s    frag_color = vec4(s); }\n@end\n" PROG_TAIL;
    T_EQ_CSTR(msl_gen(_skcc_str_fmt(t_arena(), src, "").ptr, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "fs", "dtex.sample_compare(cmp, _");
    T_SRC_HAS(MAC, "fs", ", level(0.0))");
    T_ASSERT(pipe_src_valid(&tp));
    const char* grad = "    s += textureGrad(sampler2DShadow(dtex, cmp), vec3(uv, 0.5), vec2(0.1), vec2(0.2));\n";
    T_EQ_CSTR(msl_gen(_skcc_str_fmt(t_arena(), src, grad).ptr, _SKCC_SLANG_BIT(MAC)), "a shadow texture lookup with gradients is not supported by metal_macos");
    T_EQ_CSTR(msl_gen(_skcc_str_fmt(t_arena(), src, grad).ptr, _SKCC_SLANG_BIT(IOS)), "");
    T_SRC_HAS(IOS, "fs", "gradient2d(");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_scalar_geometric) {
    // MSL has no geometric functions on scalars
    T_EQ_CSTR(msl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\n"
        "void main() { float x = position.x, y = position.y, z = position.z;\n"
        "    col = vec4(length(x) + distance(x, y) + normalize(x), reflect(x, y), refract(x, y, z), faceforward(x, y, z)); gl_Position = position; }\n@end\n"
        "@fs fs\nin vec4 col;\nout vec4 frag_color;\nvoid main() { frag_color = col; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "vs", "abs(_");
    T_SRC_HAS(MAC, "vs", "sign(_");
    T_SRC_HAS_NOT(MAC, "vs", "length(");
    T_SRC_HAS_NOT(MAC, "vs", "normalize(");
    T_SRC_HAS_NOT(MAC, "vs", "reflect(");
    T_SRC_HAS_NOT(MAC, "vs", "refract(");
    T_SRC_HAS_NOT(MAC, "vs", "faceforward(");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(msl_reserved_names) {
    // Metal macros and keywords as variable and resource names
    T_EQ_CSTR(msl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\n"
        "void main() { float FLT_MAX = position.x; float M_PI_F = position.y; float NAN = position.z;\n"
        "    for (int i = 0; i < int(position.w); i++) { FLT_MAX += M_PI_F; NAN *= FLT_MAX; }\n"
        "    col = vec4(FLT_MAX, M_PI_F, NAN, 1.0); gl_Position = position; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D device;\nlayout(binding=0) uniform sampler level;\nin vec4 col;\nout vec4 frag_color;\n"
        "void main() { frag_color = col * textureLod(sampler2D(device, level), col.xy, 1.0); }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(MAC)), "");
    T_SRC_HAS(MAC, "vs", "FLT_MAX_");
    T_SRC_HAS(MAC, "vs", "M_PI_F_");
    T_SRC_HAS(MAC, "vs", "NAN_");
    T_SRC_HAS(MAC, "fs", "texture2d<float> device_ [[texture(0)]], sampler level_ [[sampler(0)]]");
    T_ASSERT(pipe_src_valid(&tp));
}

void suite_back_msl(void) {
    RUN(msl_texcube);
    RUN(msl_packed_layout);
    RUN(msl_storage_buffers);
    RUN(msl_array_copy);
    RUN(msl_fragment_builtins);
    RUN(msl_vertex_options);
    RUN(msl_textures);
    RUN(msl_storage_images);
    RUN(msl_functions);
    RUN(msl_dual_source);
    RUN(msl_discard_return);
    RUN(msl_io_matrix_array);
    RUN(msl_depth_textures);
    RUN(msl_shadow_lookups);
    RUN(msl_scalar_geometric);
    RUN(msl_reserved_names);
}

// unity build: macros are local to this file
#undef MAC
#undef IOS
#undef PROG_TAIL
#undef TRIVIAL_VS
#undef TRIVIAL_FS
