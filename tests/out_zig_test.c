// LLM maintained
// Zig module writer (out/zig.c) tests, see doc/spec/08-output-formats.md.
#include "test.h"
#include "pipe.h"
#include "out/zig.h"
#include <string.h>


static const char* zig_src =
    "@module tc\n"
    "@header const m = @import(\"math.zig\")\n"
    "@ctype mat4 m.Mat4\n"
    "@const bool use_light true\n"
    "@const uint num_lights 4\n"
    "@vs vs\n"
    "layout(binding=0) uniform vs_params { mat4 mvp; float scale; vec2 offset; };\n"
    "struct item { vec3 pos; uint flags; };\n"
    "layout(binding=0) readonly buffer items_buf { item items[]; };\n"
    "in vec4 pos;\nout vec2 uv;\n"
    "void main() { gl_Position = mvp * pos * scale + vec4(items[0].pos, 0.0); uv = offset; }\n"
    "@end\n"
    "@fs fs\n"
    "layout(binding=1) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
    "in vec2 uv;\nout vec4 frag_color;\n"
    "void main() { frag_color = texture(sampler2D(tex, smp), uv); }\n"
    "@end\n"
    "@program tex_cube vs fs\n";

#define T_HAS(s, text) do { \
    test_state.num_checks++; \
    if (!pipe_has(s, text)) { test_failf(__FILE__, __LINE__, "'%s' not found", text); return; } \
} while (0)

#define T_HAS_NOT(s, text) do { \
    test_state.num_checks++; \
    if (pipe_has(s, text)) { test_failf(__FILE__, __LINE__, "'%s' found", text); return; } \
} while (0)

static _skcc_str_t module(const char* s, uint32_t slangs, bool reflection) {
    _skcc_str_t err = pipe_run(&tp, s, slangs, PIPE_BACKEND);
    if (err.len > 0) {
        return err;
    }
    out_desc_t d = pipe_out_desc(&tp, slangs, "texcube.zig");
    d.reflection = reflection;
    return out_zig(t_arena(), &d);
}

TEST(zig_sections) {
    _skcc_str_t z = module(zig_src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410) | _SKCC_SLANG_BIT(_SKCC_SLANG_METAL_MACOS), false);
    T_ASSERT(_skcc_str_starts_with(z, _SKCC_STR("const sg = @import(\"sokol\").gfx;\nconst std = @import(\"std\");\nconst m = @import(\"math.zig\");\n//\n//    #version:1#")));
    T_HAS(z, "//        Get shader desc: shd.texCubeShaderDesc(sg.queryBackend());\n");
    T_HAS(z, "//            Zig struct: VsParams\n");
    T_HAS(z, "//            Image type: ._2D\n");
    // no module prefix in Zig
    T_HAS(z, "pub const use_light: bool = true;\n");
    T_HAS(z, "pub const num_lights: u32 = 4;\n");
    T_HAS(z, "pub const ATTR_tex_cube_pos = 0;\n");
    T_HAS(z, "pub const UB_vs_params = 0;\n");
    T_HAS(z, "pub const VIEW_items_buf = 0;\n");
    T_HAS(z, "pub const VIEW_tex = 1;\n");
    T_HAS(z, "pub const SMP_smp = 0;\n");
    T_HAS_NOT(z, "tc_");
    // arrays and desc function
    T_HAS(z, "const vs_source_glsl410 = [");
    T_HAS(z, "pub fn texCubeShaderDesc(backend: sg.Backend) sg.ShaderDesc {\n    var desc: sg.ShaderDesc = .{};\n    desc.label = \"tex_cube_shader\";\n    switch (backend) {\n        .GLCORE => {\n");
    T_HAS(z, "            desc.vertex_func.source = &vs_source_glsl410;\n");
    T_HAS(z, "            desc.uniform_blocks[0].stage = .VERTEX;\n            desc.uniform_blocks[0].layout = .STD140;\n");
    T_HAS(z, "            desc.views[1].texture.image_type = ._2D;\n");
    T_HAS(z, "        .METAL_MACOS => {\n");
    T_HAS(z, "        },\n        else => {},\n    }\n    return desc;\n}\n");
    T_HAS_NOT(z, "pub fn texCubeAttrSlot");
}

TEST(zig_structs) {
    _skcc_str_t z = module(zig_src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), false);
    // uniform block: first item aligned to the block, the rest align(1)
    T_HAS(z, "pub const VsParams = extern struct {\n"
             "    mvp: m.Mat4 align(16),\n"
             "    scale: f32 align(1),\n"
             "    _pad_68: [4]u8 align(1) = undefined,\n"
             "    offset: [2]f32 align(1),\n"
             "};\n");
    // std430 struct
    T_HAS(z, "pub const Item = extern struct {\n"
             "    pos: [3]f32 align(16),\n"
             "    flags: u32 align(1),\n"
             "};\n");
}

TEST(zig_reflection) {
    _skcc_str_t z = module(zig_src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), true);
    T_HAS(z, "pub fn texCubeAttrSlot(attr_name: []const u8) ?usize {\n"
             "    if (std.mem.eql(u8, attr_name, \"pos\")) {\n"
             "        return 0;\n"
             "    }\n"
             "    return null;\n"
             "}\n");
    T_HAS(z, "    if (std.mem.eql(u8, ub_name, \"vs_params\")) {\n        return @sizeOf(VsParams);\n    }\n");
    T_HAS(z, "pub fn texCubeUniformDesc(ub_name: []const u8, u_name: []const u8) ?sg.GlslShaderUniform {\n");
    T_HAS(z, "            desc.type = .MAT4;\n");
    // no storage images: the parameter is discarded
    T_HAS(z, "pub fn texCubeStorageImageSlot(simg_name: []const u8) ?usize {\n    _ = simg_name;\n    return null;\n}\n");
}

void suite_out_zig(void) {
    RUN(zig_sections);
    RUN(zig_structs);
    RUN(zig_reflection);
}

// unity build: macros are local to this file
#undef T_HAS
#undef T_HAS_NOT
