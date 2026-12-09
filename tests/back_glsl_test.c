// LLM maintained
// GLSL backend and textgen tests, see doc/spec/07-backends.md.
#include "test.h"
#include "pipe.h"
#include <string.h>


#define PROG_TAIL "@program p vs fs\n"
#define TRIVIAL_VS "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
#define TRIVIAL_FS "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"

// runs the pipeline for one slang, returns the first error
static _skcc_str_t glsl_gen(const char* src, _skcc_slang_t slang) {
    tp.no_opt = false;
    return pipe_run(&tp, src, _SKCC_SLANG_BIT(slang), PIPE_BACKEND);
}

// without the optimizer: functions stay functions
static _skcc_str_t gen_no_opt(const char* src, _skcc_slang_t slang) {
    tp.no_opt = true;
    _skcc_str_t err = pipe_run(&tp, src, _SKCC_SLANG_BIT(slang), PIPE_BACKEND);
    tp.no_opt = false;
    return err;
}

#define T_HAS T_SRC_HAS
#define T_HAS_NOT T_SRC_HAS_NOT

static const char* glsl_texcube_src =
    "@vs vs\n"
    "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
    "in vec4 pos;\nin vec4 color0;\nin vec2 texcoord0;\nout vec4 color;\nout vec2 uv;\n"
    "void main() { gl_Position = mvp * pos; color = color0; uv = texcoord0 * 5.0; }\n"
    "@end\n"
    "@fs fs\n"
    "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
    "in vec4 color;\nin vec2 uv;\nout vec4 frag_color;\n"
    "void main() { frag_color = texture(sampler2D(tex, smp), uv) * color; }\n"
    "@end\n"
    PROG_TAIL;

TEST(glsl_texcube_410) {
    T_EQ_CSTR(glsl_gen(glsl_texcube_src, _SKCC_SLANG_GLSL410), "");
    T_EQ_CSTR(pipe_source(&tp, _SKCC_SLANG_GLSL410, "vs"),
        "#version 410\n"
        "\n"
        "uniform vec4 vs_params[4];\n"
        "\n"
        "layout(location = 0) in vec4 pos;\n"
        "layout(location = 1) in vec4 color0;\n"
        "layout(location = 2) in vec2 texcoord0;\n"
        "layout(location = 0) out vec4 color;\n"
        "layout(location = 1) out vec2 uv;\n"
        "\n"
        "void main()\n"
        "{\n"
        "    gl_Position = mat4(vs_params[0], vs_params[1], vs_params[2], vs_params[3]) * pos;\n"
        "    color = color0;\n"
        "    uv = texcoord0 * 5.0;\n"
        "}\n"
        "\n");
    T_EQ_CSTR(pipe_source(&tp, _SKCC_SLANG_GLSL410, "fs"),
        "#version 410\n"
        "\n"
        "uniform sampler2D tex_smp;\n"
        "\n"
        "layout(location = 0) in vec4 color;\n"
        "layout(location = 1) in vec2 uv;\n"
        "layout(location = 0) out vec4 frag_color;\n"
        "\n"
        "void main()\n"
        "{\n"
        "    frag_color = texture(tex_smp, uv) * color;\n"
        "}\n"
        "\n");
}

TEST(glsl_texcube_300es) {
    T_EQ_CSTR(glsl_gen(glsl_texcube_src, _SKCC_SLANG_GLSL300ES), "");
    T_HAS(_SKCC_SLANG_GLSL300ES, "vs", "#version 300 es\n\nuniform vec4 vs_params[4];\n");
    // ES varyings have no location, vertex inputs keep it
    T_HAS(_SKCC_SLANG_GLSL300ES, "vs", "layout(location = 0) in vec4 pos;\n");
    T_HAS(_SKCC_SLANG_GLSL300ES, "vs", "\nout vec4 color;\n");
    T_HAS_NOT(_SKCC_SLANG_GLSL300ES, "vs", "precision");
    T_HAS(_SKCC_SLANG_GLSL300ES, "fs", "#version 300 es\nprecision mediump float;\nprecision highp int;\n");
    T_HAS(_SKCC_SLANG_GLSL300ES, "fs", "uniform highp sampler2D tex_smp;\n");
    T_HAS(_SKCC_SLANG_GLSL300ES, "fs", "\nin highp vec4 color;\n");
    T_HAS(_SKCC_SLANG_GLSL300ES, "fs", "layout(location = 0) out highp vec4 frag_color;\n");
}

TEST(glsl_es_function_precision) {
    T_EQ_CSTR(gen_no_opt(
        TRIVIAL_VS
        "@fs fs\n"
        "out vec4 c;\n"
        "float lum(vec3 v) { return dot(v, vec3(0.299, 0.587, 0.114)); }\n"
        "void put(float x) { c = vec4(x); }\n"
        "void main() { put(lum(vec3(1.0))); }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL300ES), "");
    T_HAS(_SKCC_SLANG_GLSL300ES, "fs", "highp float lum(inout highp vec3 v)");
    T_HAS(_SKCC_SLANG_GLSL300ES, "fs", "\nvoid put(inout highp float x)");
}

TEST(glsl_flattened_ub) {
    T_EQ_CSTR(glsl_gen(
        "@vs vs\n"
        "layout(binding=0) uniform params { vec4 a[4]; float f; vec2 v; };\n"
        "layout(location=0) in int idx;\n"
        "void main() { gl_Position = a[idx] * f + v.xyxy + a[2]; }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "uniform vec4 params[5];\n");
    // dynamic index in vec4 units, constant offsets in bytes
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "params[idx]");
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "params[4].x");
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "params[4].zw");
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "params[2]");
}

TEST(glsl_struct_ub) {
    // a block of mixed types is not flattened
    T_EQ_CSTR(glsl_gen(
        "@vs vs\n"
        "layout(binding=0) uniform params { vec4 a; int n; };\n"
        "void main() { gl_Position = a * float(n); }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "struct params\n{\n    vec4 a;\n    int n;\n};\n");
    T_HAS(_SKCC_SLANG_GLSL410, "vs", "uniform params ");
}

TEST(glsl_storage_430) {
    T_EQ_CSTR(glsl_gen(
        "@vs vs\n"
        "struct item { vec4 pos; };\n"
        "layout(binding=0) readonly buffer items { item data[]; };\n"
        "void main() { gl_Position = data[gl_VertexIndex].pos; }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_GLSL430), "");
    T_HAS(_SKCC_SLANG_GLSL430, "vs", "layout(binding = 0, std430) readonly buffer items\n");
    T_HAS(_SKCC_SLANG_GLSL430, "vs", "gl_VertexID");
    T_HAS_NOT(_SKCC_SLANG_GLSL430, "vs", "gl_VertexIndex");
}

TEST(glsl_version_errors) {
    const char* sbuf_src =
        "@vs vs\n"
        "struct item { vec4 pos; };\n"
        "layout(binding=0) readonly buffer items { item data[]; };\n"
        "void main() { gl_Position = data[0].pos; }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL;
    // runtime features (sokol_gfx feature flags) give a warning, the code is written (as sokol-shdc)
    T_EQ_CSTR(glsl_gen(sbuf_src, _SKCC_SLANG_GLSL410), "");
    T_ASSERT(pipe_has_warning(&tp, "storage buffers is not supported by glsl410"));
    T_SRC_HAS(_SKCC_SLANG_GLSL410, "vs", "#version 410\n");
    T_SRC_HAS(_SKCC_SLANG_GLSL410, "vs", "readonly buffer items\n");
    T_EQ_CSTR(glsl_gen(sbuf_src, _SKCC_SLANG_GLSL300ES), "");
    T_ASSERT(pipe_has_warning(&tp, "storage buffers is not supported by glsl300es"));
    T_EQ_CSTR(glsl_gen(sbuf_src, _SKCC_SLANG_GLSL310ES), "");
    T_ASSERT(!pipe_has_warning(&tp, "not supported"));
    // after a missing runtime feature, version checks only warn
    T_EQ_CSTR(glsl_gen(
        "@cs cs\n"
        "layout(local_size_x=32) in;\n"
        "struct item { uint n; };\n"
        "layout(binding=0) buffer items { item data[]; };\n"
        "void main() { atomicAdd(data[0].n, 1u); }\n"
        "@end\n@program p cs\n", _SKCC_SLANG_GLSL410), "");
    T_ASSERT(pipe_has_warning(&tp, "compute shaders is not supported by glsl410"));
    T_ASSERT(pipe_has_warning(&tp, "atomic functions is not supported by glsl410"));
    T_SRC_HAS(_SKCC_SLANG_GLSL410, "cs", "atomicAdd(");
    // also for code before the storage buffer declaration (struct declarations)
    T_EQ_CSTR(glsl_gen(
        "@vs vs\n"
        "struct item { vec4 v; };\n"
        "layout(binding=0) readonly buffer sbuf { item items[]; };\n"
        "struct loc { vec4 m[2][2]; };\n"
        "void main() { loc it; it.m[1][1] = items[gl_VertexIndex].v; gl_Position = it.m[1][1]; }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_ASSERT(pipe_has_warning(&tp, "arrays of arrays is not supported by glsl410"));
    // each feature is reported once
    T_EQ_CSTR(glsl_gen(
        "@vs vs\n"
        "layout(location=0) in uvec4 v;\n"
        "void main() { gl_Position = vec4(bitCount(v.x) + bitCount(v.y)); }\n"
        "@end\n" TRIVIAL_FS PROG_TAIL, _SKCC_SLANG_GLSL300ES), "bitCount is not supported by glsl300es");
    T_EQ_INT(tp.diag.num_errors, 1);
}

TEST(glsl_es_image_atomics) {
    T_EQ_CSTR(glsl_gen(
        "@cs cs\n"
        "layout(local_size_x=32) in;\n"
        "layout(binding=0, r32ui) uniform uimage2D img;\n"
        "void main() { imageAtomicAdd(img, ivec2(0), 1u); }\n"
        "@end\n@program p cs\n", _SKCC_SLANG_GLSL310ES), "");
    T_HAS(_SKCC_SLANG_GLSL310ES, "cs", "#version 310 es\n#extension GL_OES_shader_image_atomic : require\n");
    T_HAS(_SKCC_SLANG_GLSL310ES, "cs", "imageAtomicAdd(img, ivec2(0, 0), 1u)");
    T_EQ_CSTR(glsl_gen(
        "@cs cs\n"
        "layout(local_size_x=32) in;\n"
        "layout(binding=0, r32ui) uniform uimage2D img;\n"
        "void main() { imageAtomicAdd(img, ivec2(0), 1u); }\n"
        "@end\n@program p cs\n", _SKCC_SLANG_GLSL430), "");
    T_HAS_NOT(_SKCC_SLANG_GLSL430, "cs", "#extension");
}

TEST(glsl_texture_param_error) {
    T_EQ_CSTR(gen_no_opt(
        TRIVIAL_VS
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "out vec4 c;\n"
        "vec4 get(texture2D t, sampler s) { return texture(sampler2D(t, s), vec2(0.0)); }\n"
        "void main() { c = get(tex, smp); }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL410), "functions with texture or sampler parameters are not supported yet");
    // reported once, not per parameter, argument and use
    T_EQ_INT(tp.diag.num_errors, 1);
    // the inliner removes the function
    T_EQ_CSTR(glsl_gen(
        TRIVIAL_VS
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "out vec4 c;\n"
        "vec4 get(texture2D t, sampler s) { return texture(sampler2D(t, s), vec2(0.0)); }\n"
        "void main() { c = get(tex, smp); }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "c = texture(tex_smp, vec2(0.0, 0.0));");
    T_HAS_NOT(_SKCC_SLANG_GLSL410, "fs", "get(");
}

TEST(glsl_shadow) {
    T_EQ_CSTR(glsl_gen(
        "@vs vs\nout vec3 uvz;\nvoid main() { gl_Position = vec4(0.0); uvz = vec3(0.5); }\n@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D shadow_map;\nlayout(binding=0) uniform samplerShadow smp;\n"
        "in vec3 uvz;\nout vec4 c;\n"
        "void main() { c = vec4(texture(sampler2DShadow(shadow_map, smp), uvz)); }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "uniform sampler2DShadow shadow_map_smp;\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "texture(shadow_map_smp, vec3(_19.xy, _19.z))");
}

TEST(glsl_control_flow) {
    T_EQ_CSTR(glsl_gen(
        "@vs vs\nflat out int mode;\nvoid main() { gl_Position = vec4(0.0); mode = gl_VertexIndex; }\n@end\n"
        "@fs fs\n"
        "layout(location=0) flat in int mode;\nout vec4 c;\n"
        "void main() {\n"
        "    float acc = 0.0;\n"
        "    for (int i = 0; i < mode; i++) { if (i == 3) { continue; } acc += 1.0; }\n"
        "    switch (mode) {\n"
        "        case 0: acc += 1.0;\n"
        "        case 1: acc += 2.0; break;\n"
        "        default: acc -= 1.0;\n"
        "    }\n"
        "    if (acc < 0.0) { discard; }\n"
        "    c = vec4(acc);\n"
        "}\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "for (;;)\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "continue;\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "switch (mode)\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "case 0:\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "default:\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "discard;\n");
    // a void return at the end of main is omitted
    T_HAS_NOT(_SKCC_SLANG_GLSL410, "fs", "return;");
}

TEST(glsl_names) {
    // a name used twice gets a '_<id>' suffix, '__' runs are collapsed
    T_EQ_CSTR(gen_no_opt(
        TRIVIAL_VS
        "@fs fs\n"
        "out vec4 c;\n"
        "void main() {\n"
        "    float a__b = 1.0;\n"
        "    { float x = a__b * 2.0; c = vec4(x); }\n"
        "    { float x = a__b * 3.0; c += vec4(x); }\n"
        "}\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "a_b");
    T_HAS_NOT(_SKCC_SLANG_GLSL410, "fs", "a__b");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "    float x;\n");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "    float x_19;\n");
}

TEST(glsl_shared_operand) {
    // a forwarded value written once per component gets a temporary
    T_EQ_CSTR(glsl_gen(
        "@vs vs\nout vec3 v;\nout vec4 w;\nvoid main() { gl_Position = vec4(0.0); v = vec3(1.0); w = vec4(2.0); }\n@end\n"
        "@fs fs\n"
        "in vec3 v;\nin vec4 w;\nout vec4 c;\n"
        "void main() { vec4 r = w; r.xyz = sqrt(v); c = r; }\n"
        "@end\n" PROG_TAIL, _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", " = sqrt(v);\n");
    T_HAS_NOT(_SKCC_SLANG_GLSL410, "fs", "sqrt(v).x");
}

TEST(glsl_member_names) {
    // members keep their names: sokol_gfx GL finds uniforms by name ("p._texture"),
    // SPIRV-Cross reserved names get a '_' prefix like in sokol-shdc
    T_EQ_CSTR(glsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(binding=0) uniform fs_params { int main; vec4 texture; } p;\nout vec4 c;\n"
        "void main() { c = p.texture * float(p.main); }\n@end\n" PROG_TAIL, _SKCC_SLANG_GLSL430), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "fs", "    int main;\n    vec4 _texture;\n");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "fs", "p._texture * float(p.main)");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(glsl_double_negate) {
    // "-" before a negative operand gets parentheses ("--" is the decrement operator)
    T_EQ_CSTR(glsl_gen(
        TRIVIAL_VS
        "@fs fs\nlayout(binding=0) uniform fs_params { float s; };\nout vec4 c;\n"
        "vec3 flip(vec3 v) { return -v; }\n"
        "void main() { float x = s * 2.0; float a = -(-x); c = vec4(a, x, flip(-vec3(s)).x, 1.0); }\n@end\n" PROG_TAIL,
        _SKCC_SLANG_GLSL410), "");
    T_HAS(_SKCC_SLANG_GLSL410, "fs", "-(-");
    T_HAS_NOT(_SKCC_SLANG_GLSL410, "fs", "--");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(glsl_sample_mask_in) {
    // gl_SampleMaskIn and gl_SampleMask share the SampleMask built-in
    T_EQ_CSTR(glsl_gen(
        TRIVIAL_VS
        "@fs fs\nout vec4 c;\n"
        "void main() { c = vec4(1.0); gl_SampleMask[0] = gl_SampleMaskIn[0] & 1; }\n@end\n" PROG_TAIL,
        _SKCC_SLANG_GLSL430), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "fs", "gl_SampleMask[0] = gl_SampleMaskIn[0] & 1;");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(glsl_builtin_function_names) {
    // locals are declared at the top of the function: a local with the
    // name of a built-in function gets a '_' suffix, it would hide the function
    T_EQ_CSTR(glsl_gen(
        "@vs vs\nin vec4 position;\nout vec4 col;\nflat out int idx;\n"
        "void main() { gl_Position = position; col = position; idx = int(position.z); }\n@end\n"
        "@fs fs\nin vec4 col;\nflat in int idx;\nout vec4 frag_color;\n"
        "void main() {\n"
        "    float r;\n"
        "    { float floor[4] = float[4](col.x, col.y, col.z, col.w); floor[idx & 3] = 2.0; r = floor[idx]; }\n"
        "    float c;\n"
        "    { float clamp = col.x * 2.0; c = clamp; }\n"
        "    frag_color = vec4(floor(r), clamp(r, 0.0, 1.0), c, 1.0);\n"
        "}\n@end\n" PROG_TAIL, _SKCC_SLANG_GLSL430), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "fs", "float floor_[4];");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "fs", " = floor_[idx];");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "fs", "floor(_");
    T_SRC_HAS_NOT(_SKCC_SLANG_GLSL430, "fs", "float floor[");
    T_ASSERT(pipe_src_valid(&tp));
    // every built-in function name is reserved
    for (int i = 1; i < _SKCC_BI_NUM; i++) {
        T_ASSERT(_skcc_glsl_reserved(_skcc_str_from_cstr(_skcc_builtins_fn_name((_skcc_builtin_fn_t)i))));
    }
    T_ASSERT(_skcc_glsl_reserved(_SKCC_STR("main")));
    T_ASSERT(_skcc_glsl_reserved(_SKCC_STR("input")));
    T_ASSERT(!_skcc_glsl_reserved(_SKCC_STR("color")));
}

TEST(glsl_vertex_shadow_lookups) {
    // cube and 2D array shadow lookups outside of fragment shaders: textureGrad with zero gradients
    const char* vs =
        "@vs vs\nlayout(binding=0) uniform textureCube tcube;\nlayout(binding=1) uniform texture2DArray tarr;\n"
        "layout(binding=0) uniform samplerShadow smp;\n"
        "in vec4 position;\nout vec4 a;\n"
        "void main() { gl_Position = position; a = vec4(0.0);\n"
        "    a.x = texture(samplerCubeShadow(tcube, smp), position);\n"
        "    a.y = texture(sampler2DArrayShadow(tarr, smp), position);\n}\n@end\n"
        "@fs fs\nin vec4 a;\nout vec4 frag_color;\nvoid main() { frag_color = a; }\n@end\n" PROG_TAIL;
    T_EQ_CSTR(glsl_gen(vs, _SKCC_SLANG_GLSL410), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL410, "vs", "a.x = textureGrad(tcube_smp, vec4(_");
    T_SRC_HAS(_SKCC_SLANG_GLSL410, "vs", ".w), vec3(0.0), vec3(0.0));");
    T_SRC_HAS(_SKCC_SLANG_GLSL410, "vs", ".w), vec2(0.0), vec2(0.0));");
    T_ASSERT(pipe_src_valid(&tp));
    T_EQ_CSTR(glsl_gen(vs, _SKCC_SLANG_GLSL300ES), "");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(glsl_readonly_images) {
    // storage images that are never written are readonly, images that are
    // never read are writeonly (as sokol-shdc)
    const char* src =
        "@cs cs\nlayout(local_size_x=8, local_size_y=8) in;\n"
        "layout(binding=0, rgba8) uniform image2D src;\nlayout(binding=1, rgba8) uniform writeonly image2D dst;\n"
        "layout(binding=2, r32ui) uniform uimage2D cnt;\nlayout(binding=3, r32f) uniform image2D rw;\n"
        "layout(binding=4, rgba8) uniform image2D dst2;\n"
        "void main() { ivec2 p = ivec2(gl_GlobalInvocationID.xy); vec4 c = imageLoad(src, p) + imageLoad(rw, p);\n"
        "    imageStore(dst, p, c); imageStore(rw, p, c); imageAtomicAdd(cnt, p, 1u); imageStore(dst2, p, c); }\n@end\n@program p cs\n";
    T_EQ_CSTR(glsl_gen(src, _SKCC_SLANG_GLSL430), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "cs", "layout(binding = 0, rgba8) uniform readonly image2D src;");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "cs", "layout(binding = 1, rgba8) uniform writeonly image2D dst;");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "cs", "layout(binding = 2, r32ui) uniform uimage2D cnt;");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "cs", "layout(binding = 3, r32f) uniform image2D rw;");
    T_SRC_HAS(_SKCC_SLANG_GLSL430, "cs", "layout(binding = 4, rgba8) uniform writeonly image2D dst2;");
    T_ASSERT(pipe_src_valid(&tp));
    T_EQ_CSTR(glsl_gen(src, _SKCC_SLANG_GLSL310ES), "");
    T_SRC_HAS(_SKCC_SLANG_GLSL310ES, "cs", "uniform readonly highp image2D src;");
    T_SRC_HAS(_SKCC_SLANG_GLSL310ES, "cs", "uniform writeonly highp image2D dst2;");
    T_ASSERT(pipe_src_valid(&tp));
}

TEST(glsl_combined_name_collision) {
    // the combined texture-sampler 'tex_smp' must not hide a varying (sokol-shdc fails too)
    T_EQ_CSTR(glsl_gen(
        "@vs vs\nin vec4 position;\nout vec2 tex_smp;\nvoid main() { gl_Position = position; tex_smp = position.xy; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\nin vec2 tex_smp;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(tex, smp), tex_smp); }\n@end\n" PROG_TAIL, _SKCC_SLANG_GLSL430),
        "the combined texture-sampler name 'tex_smp' (texture 'tex', sampler 'smp') is already the name of another variable");
}

void suite_back_glsl(void) {
    RUN(glsl_texcube_410);
    RUN(glsl_double_negate);
    RUN(glsl_sample_mask_in);
    RUN(glsl_builtin_function_names);
    RUN(glsl_texcube_300es);
    RUN(glsl_es_function_precision);
    RUN(glsl_flattened_ub);
    RUN(glsl_struct_ub);
    RUN(glsl_storage_430);
    RUN(glsl_version_errors);
    RUN(glsl_es_image_atomics);
    RUN(glsl_texture_param_error);
    RUN(glsl_shadow);
    RUN(glsl_control_flow);
    RUN(glsl_names);
    RUN(glsl_shared_operand);
    RUN(glsl_member_names);
    RUN(glsl_vertex_shadow_lookups);
    RUN(glsl_readonly_images);
    RUN(glsl_combined_name_collision);
}

// unity build: macros are local to this file
#undef PROG_TAIL
#undef TRIVIAL_VS
#undef TRIVIAL_FS
#undef T_HAS
#undef T_HAS_NOT
