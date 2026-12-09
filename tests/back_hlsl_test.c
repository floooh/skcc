// LLM maintained
// HLSL backend tests, see doc/spec/07-backends.md.
#include "test.h"
#include "pipe.h"


#define H5 _SKCC_SLANG_HLSL5
#define PROG_TAIL "@program p vs fs\n"
#define TRIVIAL_VS "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"

static _skcc_str_t hlsl_gen(const char* src, uint32_t slangs) {
    return pipe_run(&tp, src, slangs, PIPE_BACKEND);
}

TEST(hlsl_texcube) {
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\n"
        "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
        "in vec4 pos;\nin vec4 color0;\nin vec2 texcoord0;\nout vec4 color;\nout vec2 uv;\n"
        "void main() { gl_Position = mvp * pos; color = color0; uv = texcoord0 * 5.0; }\n"
        "@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "in vec4 color;\nin vec2 uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(tex, smp), uv) * color; }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL4) | _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs", "cbuffer vs_params : register(b0)\n{\n    row_major float4x4 ");
    T_SRC_HAS(H5, "vs", "_mvp : packoffset(c0);\n");
    T_SRC_HAS(H5, "vs", "    float4 pos : TEXCOORD0;\n    float4 color0 : TEXCOORD1;\n    float2 texcoord0 : TEXCOORD2;\n");
    T_SRC_HAS(H5, "vs", "    float4 color : TEXCOORD0;\n    float2 uv : TEXCOORD1;\n    float4 gl_Position : SV_Position;\n");
    T_SRC_HAS(H5, "vs", "skcc_output main(skcc_input stage_input)\n");
    T_SRC_HAS(H5, "vs", "stage_output.gl_Position = mul(stage_input.pos, ");
    T_SRC_HAS(H5, "vs", "    return stage_output;\n}\n");
    T_SRC_HAS(H5, "fs", "Texture2D<float4> tex : register(t0);\nSamplerState smp : register(s0);\n");
    T_SRC_HAS(H5, "fs", "    float4 frag_color : SV_Target0;\n");
    T_SRC_HAS(H5, "fs", "tex.Sample(smp, stage_input.uv) * stage_input.color;\n");
    T_SRC_HAS(_SKCC_SLANG_HLSL4, "fs", "tex.Sample(smp, stage_input.uv)");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_cbuffer_offsets) {
    // std140 offsets as packoffset: a 0, b 16, c 28, d 32, e 48
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\n"
        "layout(binding=1) uniform params { float a; vec3 b; float c; vec2 d; vec4 e[2]; };\n"
        "void main() { gl_Position = vec4(b, a + c) + vec4(d, d) + e[1]; }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs", "cbuffer params : register(b1)\n");
    T_SRC_HAS(H5, "vs", "_a : packoffset(c0);\n");
    T_SRC_HAS(H5, "vs", "_b : packoffset(c1);\n");
    T_SRC_HAS(H5, "vs", "_c : packoffset(c1.w);\n");
    T_SRC_HAS(H5, "vs", "_d : packoffset(c2);\n");
    T_SRC_HAS(H5, "vs", "_e[2] : packoffset(c3);\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_storage_buffers) {
    T_EQ_CSTR(hlsl_gen(
        "@cs cs\n"
        "layout(local_size_x=64) in;\n"
        "struct particle { vec2 pos; vec2 vel; };\n"
        "layout(binding=0) readonly buffer in_buf { particle prt_in[]; };\n"
        "layout(binding=1) buffer out_buf { particle prt_out[]; };\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    particle p = prt_in[i];\n"
        "    p.pos += p.vel;\n"
        "    prt_out[i] = p;\n"
        "    prt_out[i].vel.y = float(prt_in.length());\n"
        "}\n"
        "@end\n"
        "@program p cs\n", _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "cs", "ByteAddressBuffer ");
    T_SRC_HAS(H5, "cs", "RWByteAddressBuffer ");
    T_SRC_HAS(H5, "cs", " : register(u0);\n");
    T_SRC_HAS(H5, "cs", "[numthreads(64, 1, 1)]\nvoid main(skcc_input stage_input)\n");
    T_SRC_HAS(H5, "cs", "    uint3 gl_GlobalInvocationID : SV_DispatchThreadID;\n");
    T_SRC_HAS(H5, "cs", "asfloat(");
    T_SRC_HAS(H5, "cs", ".Load2(");
    T_SRC_HAS(H5, "cs", ".Store2(");
    T_SRC_HAS(H5, "cs", ".GetDimensions(");
    T_ASSERT(pipe_src_valid(&tp));
    // hlsl4 has no compute shaders: a warning, the code is written (as sokol-shdc)
    T_EQ_CSTR(hlsl_gen("@cs cs\nlayout(local_size_x=64) in;\nvoid main() {}\n@end\n@program p cs\n", _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL4)), "");
    T_ASSERT(pipe_has_warning(&tp, "compute shaders is not supported by hlsl4"));
    T_SRC_HAS(_SKCC_SLANG_HLSL4, "cs", "[numthreads(64, 1, 1)]");
}

TEST(hlsl_vertex_pull) {
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\n"
        "struct vtx { vec4 pos; vec4 color; };\n"
        "layout(binding=0) readonly buffer ssbo { vtx v[]; };\n"
        "out vec4 color;\n"
        "void main() { gl_Position = v[gl_VertexIndex].pos; color = v[gl_VertexIndex].color; }\n"
        "@end\n"
        "@fs fs\nin vec4 color;\nout vec4 c;\nvoid main() { c = color; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs", "    uint gl_VertexIndex : SV_VertexID;\n");
    T_SRC_HAS(H5, "vs", ".Load4(int(stage_input.gl_VertexIndex) * 32 + 16)");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_fragment_builtins) {
    T_EQ_CSTR(hlsl_gen(
        TRIVIAL_VS
        "@fs fs\nout vec4 c;\n"
        "void main() { c = gl_FragCoord * float(gl_SampleMaskIn[0]); gl_SampleMask[0] = 1; gl_FragDepth = 0.5; }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "    float4 gl_FragCoord : SV_Position;\n");
    T_SRC_HAS(H5, "fs", "    uint gl_SampleMaskIn : SV_Coverage;\n");
    T_SRC_HAS(H5, "fs", "    uint gl_SampleMask : SV_Coverage;\n");
    T_SRC_HAS(H5, "fs", "    float gl_FragDepth : SV_Depth;\n");
    T_SRC_HAS(H5, "fs", "stage_input.gl_FragCoord.w = 1.0 / stage_input.gl_FragCoord.w;\n");
    T_SRC_HAS(H5, "fs", "int gl_SampleMaskIn[1] = { int(stage_input.gl_SampleMaskIn) };\n");
    T_SRC_HAS(H5, "fs", "stage_output.gl_SampleMask = uint(gl_SampleMask[0]);\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_vertex_options) {
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\n@hlsl_options flip_vert_y fixup_clipspace\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs", "stage_output.gl_Position.z = (stage_output.gl_Position.z + stage_output.gl_Position.w) * 0.5;\n");
    T_SRC_HAS(H5, "vs", "stage_output.gl_Position.y = -stage_output.gl_Position.y;\n    return stage_output;\n");
}

TEST(hlsl_shadow_and_queries) {
    T_EQ_CSTR(hlsl_gen(
        TRIVIAL_VS
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "layout(binding=1) uniform texture2D img;\nlayout(binding=1) uniform sampler pnt;\n"
        "out vec4 c;\n"
        "void main() {\n"
        "    float s = texture(sampler2DShadow(tex, smp), vec3(0.5, 0.5, 0.25));\n"
        "    ivec2 sz = textureSize(sampler2D(img, pnt), 0);\n"
        "    c = vec4(s) + texelFetch(sampler2D(img, pnt), sz / 2, 0) + textureLod(sampler2D(img, pnt), vec2(0.5), 1.0);\n"
        "}\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "SamplerComparisonState smp : register(s0);\n");
    T_SRC_HAS(H5, "fs", "tex.SampleCmp(smp, ");
    T_SRC_HAS(H5, "fs", "img.GetDimensions(0, _w, _h, _n);");
    T_SRC_HAS(H5, "fs", "img.Load(int3(");
    T_SRC_HAS(H5, "fs", "img.SampleLevel(pnt, ");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_names_and_math) {
    // keywords as names, GLSL mod(), sign(), packing, matrix times vector
    T_EQ_CSTR(hlsl_gen(
        TRIVIAL_VS
        "@fs fs\n"
        "layout(binding=0) uniform params { vec4 v; mat3 m; int packed; };\n"
        "struct s_t { float texture; vec2 line; };\n"
        "out vec4 c;\n"
        "void main() {\n"
        "    s_t s = s_t(v.x, v.yz);\n"
        "    float point = mod(v.x, v.y);\n"
        "    c = vec4(m * v.xyz, point + s.texture + s.line.y) + sign(v) + unpackUnorm4x8(uint(packed));\n"
        "}\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "    float _texture;\n    float2 line_;\n");
    T_SRC_HAS(H5, "fs", "floor(");
    T_SRC_HAS(H5, "fs", "float4(sign(");
    T_SRC_HAS(H5, "fs", "mul(");
    T_SRC_HAS(H5, "fs", "/ 255.0");
    T_SRC_HAS_NOT(H5, "fs", "float point ");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_dual_source) {
    T_EQ_CSTR(hlsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(location=0, index=0) out vec4 c0;\nlayout(location=0, index=1) out vec4 c1;\n"
        "void main() { c0 = vec4(1.0); c1 = vec4(0.5); }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "    float4 c0 : SV_Target0;\n    float4 c1 : SV_Target1;\n");
}

TEST(hlsl_discard_return) {
    // each path of an entry point with an output struct returns it
    T_EQ_CSTR(hlsl_gen(TRIVIAL_VS "@fs fs\nlayout(binding=0) uniform params { vec4 v; };\nout vec4 c;\n"
        "void main() { if (v.x > 0.5) { c = v; return; } discard; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "discard;\n    return stage_output;\n}\n");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_cbuffer_member_names) {
    // a global named like a flat cbuffer member gets another name
    T_EQ_CSTR(hlsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(binding=0) uniform fs_params { vec4 color; int n; } p;\nout vec4 c;\nvec4 p_color;\n"
        "void main() { p_color = vec4(0.0); for (int i = 0; i < p.n; i++) { p_color += p.color; } c = p_color; }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "    float4 p_color : packoffset(c0);\n");
    T_SRC_HAS_NOT(H5, "fs", "static float4 p_color;");
    T_SRC_HAS_NOT(H5, "fs", "p_color + p_color;");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_intrinsic_names) {
    // locals are declared at the top of the function: a local named like an
    // intrinsic gets a '_' suffix, also intrinsics the input does not call (mod: floor)
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\nflat out int idx;\n"
        "void main() { gl_Position = position; col = position; idx = int(position.z); }\n@end\n"
        "@fs fs\nin vec4 col;\nflat in int idx;\nout vec4 frag_color;\n"
        "void main() {\n"
        "    float floor[4] = float[4](col.x, col.y, col.z, col.w);\n"
        "    float round[4] = float[4](col.x, col.y, col.z, col.w);\n"
        "    floor[idx & 3] = 2.0;\n"
        "    round[idx & 1] = 3.0;\n"
        "    frag_color = vec4(mod(col.y, floor[idx]), sign(col.x), round[idx], dot(col, col));\n"
        "}\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "fs", "float floor_[4];");
    T_SRC_HAS(H5, "fs", "float round_[4];");
    T_SRC_HAS(H5, "fs", " * floor(");
    T_ASSERT(pipe_src_valid(&tp));
    T_ASSERT(_skcc_hlsl_reserved(_SKCC_STR("HullShader")));
    T_ASSERT(_skcc_hlsl_reserved(_SKCC_STR("lerp")));
    T_ASSERT(_skcc_hlsl_reserved(_SKCC_STR("float3x4")));
    T_ASSERT(!_skcc_hlsl_reserved(_SKCC_STR("Hullshader")));
    T_ASSERT(!_skcc_hlsl_reserved(_SKCC_STR("color")));
}

TEST(hlsl_member_names) {
    // struct members can't hide functions: only keywords and types are renamed
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\n"
        "struct hit_t { float dst; float packoffset; };\n"
        "void main() { hit_t h; h.dst = position.x; h.packoffset = position.y; gl_Position = position; col = vec4(h.dst, h.packoffset, 0.0, 1.0); }\n@end\n"
        "@fs fs\nin vec4 col;\nout vec4 frag_color;\nvoid main() { frag_color = col; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs", "float dst;");
    T_SRC_HAS(H5, "vs", "float packoffset_;");
    T_ASSERT(pipe_src_valid(&tp));
    T_ASSERT(_skcc_hlsl_reserved_member(_SKCC_STR("packoffset")));
    T_ASSERT(_skcc_hlsl_reserved_member(_SKCC_STR("float4")));
    T_ASSERT(!_skcc_hlsl_reserved_member(_SKCC_STR("dst")));
    T_ASSERT(!_skcc_hlsl_reserved_member(_SKCC_STR("lerp")));
}

TEST(hlsl_storage_image_r11g11b10) {
    // r11f_g11f_b10f has 3 components
    T_EQ_CSTR(hlsl_gen(
        "@cs cs\nlayout(local_size_x=8, local_size_y=8) in;\n"
        "layout(binding=0, r11f_g11f_b10f) uniform image2D dst;\n"
        "void main() { ivec2 p = ivec2(gl_GlobalInvocationID.xy); imageStore(dst, p, imageLoad(dst, p) + vec4(1.0, 2.0, 3.0, 4.0)); }\n"
        "@end\n@program p cs\n", _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "cs", "RWTexture2D<float3> dst : register(u0);");
    T_SRC_HAS(H5, "cs", "float4(dst[");
    T_SRC_HAS(H5, "cs", ".xyz;");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_matrix_vertex_input) {
    // one float4 per GLSL column (TEXCOORD<location + column>), the matrix gets them as rows
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\nin vec4 position;\nin mat4 inst_mat;\nin mat2x3 m23;\nout vec4 col;\n"
        "void main() { gl_Position = inst_mat * position; col = vec4(m23 * position.xy, 1.0); }\n@end\n"
        "@fs fs\nin vec4 col;\nout vec4 frag_color;\nvoid main() { frag_color = col; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs",
        "    float4 position : TEXCOORD0;\n"
        "    float4 inst_mat_0 : TEXCOORD1;\n"
        "    float4 inst_mat_1 : TEXCOORD2;\n"
        "    float4 inst_mat_2 : TEXCOORD3;\n"
        "    float4 inst_mat_3 : TEXCOORD4;\n"
        "    float3 m23_0 : TEXCOORD5;\n"
        "    float3 m23_1 : TEXCOORD6;\n");
    T_SRC_HAS(H5, "vs", "float4x4 inst_mat = float4x4(stage_input.inst_mat_0, stage_input.inst_mat_1, stage_input.inst_mat_2, stage_input.inst_mat_3);\n");
    T_SRC_HAS(H5, "vs", "float2x3 m23 = float2x3(stage_input.m23_0, stage_input.m23_1);\n");
    T_SRC_HAS(H5, "vs", "mul(stage_input.position, inst_mat)");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl_matrix_array_vertex_input) {
    // arrays of matrices: one float4 per column of each element, consecutive TEXCOORDs (the
    // GLSL locations); vector and scalar arrays stay arrays
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\nin vec4 position;\nin mat2 ms[2];\nin vec4 x;\nin mat2 mm[2][2];\nin float fa[2];\nout vec4 col;\n"
        "void main() { int i = int(position.w); gl_Position = vec4(ms[i] * ms[1] * mm[1][i] * position.xy, 0.0, 1.0) + x; col = vec4(fa[i]); }\n@end\n"
        "@fs fs\nin vec4 col;\nout vec4 frag_color;\nvoid main() { frag_color = col; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5) | _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL430)), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "vs", "layout(location = 1) in mat2 ms[2];\nlayout(location = 5) in vec4 x;\nlayout(location = 6) in mat2 mm[2][2];\nlayout(location = 14) in float fa[2];\n");
    T_SRC_HAS(H5, "vs",
        "    float4 position : TEXCOORD0;\n"
        "    float2 ms_0_0 : TEXCOORD1;\n"
        "    float2 ms_0_1 : TEXCOORD2;\n"
        "    float2 ms_1_0 : TEXCOORD3;\n"
        "    float2 ms_1_1 : TEXCOORD4;\n"
        "    float4 x : TEXCOORD5;\n"
        "    float2 mm_0_0_0 : TEXCOORD6;\n");
    T_SRC_HAS(H5, "vs",
        "    float2 mm_1_1_1 : TEXCOORD13;\n"
        "    float fa[2] : TEXCOORD14;\n");
    T_SRC_HAS(H5, "vs", "float2x2 ms[2] = { float2x2(stage_input.ms_0_0, stage_input.ms_0_1), float2x2(stage_input.ms_1_0, stage_input.ms_1_1) };\n");
    T_SRC_HAS(H5, "vs", "float2x2 mm[2][2] = { { float2x2(stage_input.mm_0_0_0, stage_input.mm_0_0_1), float2x2(stage_input.mm_0_1_0, stage_input.mm_0_1_1) }, "
        "{ float2x2(stage_input.mm_1_0_0, stage_input.mm_1_0_1), float2x2(stage_input.mm_1_1_0, stage_input.mm_1_1_1) } };\n");
    T_ASSERT(pipe_src_valid(&tp));
    // the reflection has one attribute per variable at its first location, as sokol-shdc
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_ASSERT(prog);
    T_EQ_CSTR(prog->stages[_SKCC_STAGE_VS]->inputs[1].name, "ms");
    T_EQ_CSTR(prog->stages[_SKCC_STAGE_VS]->inputs[6].name, "mm");
    T_EQ_INT(prog->stages[_SKCC_STAGE_VS]->inputs[2].slot, -1);
}

TEST(hlsl_storage_image_norm) {
    // unorm and snorm formats need the element type modifier
    T_EQ_CSTR(hlsl_gen(
        "@cs cs\nlayout(local_size_x=8, local_size_y=8) in;\n"
        "layout(binding=0, rgba8) uniform image2D src;\nlayout(binding=1, rgba8_snorm) uniform writeonly image2D dst;\n"
        "layout(binding=2, rgba16f) uniform writeonly image2D dst2;\n"
        "void main() { ivec2 p = ivec2(gl_GlobalInvocationID.xy); vec4 c = imageLoad(src, p); imageStore(dst, p, c); imageStore(dst2, p, c); imageStore(src, p, c); }\n"
        "@end\n@program p cs\n", _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "cs", "RWTexture2D<unorm float4> src : register(u0);");
    T_SRC_HAS(H5, "cs", "RWTexture2D<snorm float4> dst : register(u1);");
    T_SRC_HAS(H5, "cs", "RWTexture2D<float4> dst2 : register(u2);");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(hlsl4_sample_mask) {
    // SV_Coverage needs shader model 5
    T_EQ_CSTR(hlsl_gen(
        TRIVIAL_VS "@fs fs\nout vec4 frag_color;\nvoid main() { frag_color = vec4(1.0); gl_SampleMask[0] = gl_SampleMaskIn[0] & 1; }\n@end\n" PROG_TAIL,
        _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL4)), "gl_SampleMaskIn is not supported by hlsl4");
}

TEST(hlsl_scalar_geometric) {
    // GLSL.std.450 geometric functions on scalars: HLSL has no scalar normalize, reflect, refract and faceforward
    T_EQ_CSTR(hlsl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\n"
        "void main() { float x = position.x, y = position.y, z = position.z;\n"
        "    col = vec4(length(x) + distance(x, y) + normalize(x), reflect(x, y), refract(x, y, z), faceforward(x, y, z)); gl_Position = position; }\n@end\n"
        "@fs fs\nin vec4 col;\nout vec4 frag_color;\nvoid main() { frag_color = col; }\n@end\n" PROG_TAIL, _SKCC_SLANG_BIT(H5)), "");
    T_SRC_HAS(H5, "vs", "length(_");
    T_SRC_HAS(H5, "vs", "distance(_");
    T_SRC_HAS(H5, "vs", "float(sign(_");
    T_SRC_HAS_NOT(H5, "vs", "reflect(");
    T_SRC_HAS_NOT(H5, "vs", "refract(");
    T_SRC_HAS_NOT(H5, "vs", "faceforward(");
    T_ASSERT(pipe_src_valid(&tp));
}

void suite_back_hlsl(void) {
    RUN(hlsl_texcube);
    RUN(hlsl_cbuffer_offsets);
    RUN(hlsl_storage_buffers);
    RUN(hlsl_vertex_pull);
    RUN(hlsl_fragment_builtins);
    RUN(hlsl_vertex_options);
    RUN(hlsl_shadow_and_queries);
    RUN(hlsl_names_and_math);
    RUN(hlsl_dual_source);
    RUN(hlsl_discard_return);
    RUN(hlsl_cbuffer_member_names);
    RUN(hlsl_intrinsic_names);
    RUN(hlsl_member_names);
    RUN(hlsl_storage_image_r11g11b10);
    RUN(hlsl_matrix_vertex_input);
    RUN(hlsl_matrix_array_vertex_input);
    RUN(hlsl_storage_image_norm);
    RUN(hlsl4_sample_mask);
    RUN(hlsl_scalar_geometric);
}

// unity build: macros are local to this file
#undef H5
#undef PROG_TAIL
#undef TRIVIAL_VS
