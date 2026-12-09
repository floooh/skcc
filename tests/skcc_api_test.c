// LLM maintained
// tests of the public skcc.h API (skcc_setup, skcc_compile, skcc_shader,
// skcc_shader_desc with SKCC_SOKOL_GLUE)
#include "test.h"
#include <stdlib.h>
#include <locale.h>

static const char* api_src =
    "@module mod\n"
    "@vs vs\n"
    "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
    "layout(binding=1) uniform vs_extra { vec4 offset; vec2 scale; int flag; };\n"
    "in vec4 pos;\n"
    "in vec2 texcoord0;\n"
    "out vec2 uv;\n"
    "void main() { gl_Position = mvp * pos + offset; uv = texcoord0 * scale * float(flag); }\n"
    "@end\n"
    "@fs fs\n"
    "layout(binding=0) uniform texture2D tex;\n"
    "layout(binding=0) uniform sampler smp;\n"
    "in vec2 uv;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "#ifdef RED\n"
    "    frag_color = vec4(1.0, 0.0, 0.0, 1.0);\n"
    "#else\n"
    "    frag_color = texture(sampler2D(tex, smp), uv);\n"
    "#endif\n"
    "}\n"
    "@end\n"
    "@program texcube vs fs\n";

static int api_num_logged;
static int api_num_allocs;
static int api_num_frees;

static void api_log(const char* tag, uint32_t log_level, uint32_t log_item_id, const char* message_or_null, uint32_t line_nr, const char* filename_or_null, void* user_data) {
    (void)tag;
    (void)log_level;
    (void)log_item_id;
    (void)message_or_null;
    (void)line_nr;
    (void)filename_or_null;
    (void)user_data;
    api_num_logged++;
}

static void* api_alloc(size_t size, void* user_data) {
    (void)user_data;
    api_num_allocs++;
    return malloc(size);
}

static void api_free(void* ptr, void* user_data) {
    (void)user_data;
    api_num_frees++;
    free(ptr);
}

// setup with the test logger (shuts down the default setup of main.c)
static void api_setup(void) {
    if (skcc_isvalid()) {
        skcc_shutdown();
    }
    api_num_logged = 0;
    skcc_setup(&(skcc_desc_t){ .logger.func = api_log });
}

static bool api_has(const char* s, const char* text) {
    return s && strstr(s, text);
}

TEST(api_compile_glsl) {
    api_setup();
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true } }));
    T_EQ_INT(skcc_num_messages(), 0);
    T_EQ_INT(skcc_num_programs(), 1);
    T_EQ_CSTR(_skcc_str_from_cstr(skcc_program_name(0)), "texcube");
    T_ASSERT(!skcc_program_name(1));
    skcc_shader_t s = skcc_shader("texcube", SKCC_SLANG_GLSL410);
    T_ASSERT(s.valid);
    T_ASSERT(api_has(s.vertex_func.source, "#version 410"));
    T_ASSERT(api_has(s.fragment_func.source, "#version 410"));
    T_ASSERT(!s.compute_func.source);
    T_EQ_CSTR(_skcc_str_from_cstr(s.vertex_func.entry), "main");
    T_ASSERT(!s.vertex_func.d3d11_target);
    T_EQ_CSTR(_skcc_str_from_cstr(s.label), "mod_texcube_shader");
    // vertex attributes
    T_EQ_CSTR(_skcc_str_from_cstr(s.attrs[0].name), "pos");
    T_EQ_CSTR(_skcc_str_from_cstr(s.attrs[0].glsl_name), "pos");
    T_EQ_INT(s.attrs[0].base_type, SKCC_ATTRBASETYPE_FLOAT);
    T_EQ_CSTR(_skcc_str_from_cstr(s.attrs[1].name), "texcoord0");
    T_ASSERT(!s.attrs[2].name);
    // uniform blocks: flattened and not flattened
    T_EQ_INT(s.uniform_blocks[0].stage, SKCC_SHADERSTAGE_VERTEX);
    T_EQ_CSTR(_skcc_str_from_cstr(s.uniform_blocks[0].name), "vs_params");
    T_EQ_INT(s.uniform_blocks[0].size, 64);
    T_EQ_INT(s.uniform_blocks[0].glsl_uniforms[0].type, SKCC_UNIFORMTYPE_FLOAT4);
    T_EQ_INT(s.uniform_blocks[0].glsl_uniforms[0].array_count, 4);
    T_EQ_CSTR(_skcc_str_from_cstr(s.uniform_blocks[0].glsl_uniforms[0].glsl_name), "vs_params");
    T_EQ_INT(s.uniform_blocks[1].size, 32);
    T_EQ_INT(s.uniform_blocks[2].stage, SKCC_SHADERSTAGE_NONE);
    // texture, sampler, pair
    T_EQ_INT(s.views[0].texture.stage, SKCC_SHADERSTAGE_FRAGMENT);
    T_EQ_CSTR(_skcc_str_from_cstr(s.views[0].texture.name), "tex");
    T_EQ_INT(s.views[0].texture.image_type, SKCC_IMAGETYPE_2D);
    T_EQ_INT(s.views[0].texture.sample_type, SKCC_IMAGESAMPLETYPE_FLOAT);
    T_EQ_INT(s.views[0].storage_buffer.stage, SKCC_SHADERSTAGE_NONE);
    T_EQ_INT(s.samplers[0].stage, SKCC_SHADERSTAGE_FRAGMENT);
    T_EQ_INT(s.samplers[0].sampler_type, SKCC_SAMPLERTYPE_FILTERING);
    T_EQ_INT(s.texture_sampler_pairs[0].stage, SKCC_SHADERSTAGE_FRAGMENT);
    T_EQ_INT(s.texture_sampler_pairs[0].view_slot, 0);
    T_EQ_INT(s.texture_sampler_pairs[0].sampler_slot, 0);
    T_EQ_CSTR(_skcc_str_from_cstr(s.texture_sampler_pairs[0].glsl_name), "tex_smp");
    // not compiled, not found
    T_ASSERT(!skcc_shader("texcube", SKCC_SLANG_HLSL5).valid);
    T_ASSERT(!skcc_shader("other", SKCC_SLANG_GLSL410).valid);
    T_ASSERT(!skcc_shader(0, SKCC_SLANG_GLSL410).valid);
    // out of range
    T_ASSERT(!skcc_shader("texcube", SKCC_SLANG_NUM).valid);
    T_ASSERT(!skcc_shader("texcube", (skcc_slang_t)-1).valid);
    T_ASSERT(!skcc_shader("texcube", (skcc_slang_t)1000).valid);
}

TEST(api_compile_all_families) {
    api_setup();
    skcc_slangs_t slangs = { .glsl430 = true, .hlsl5 = true, .metal_macos = true, .wgsl = true, .spirv_vk = true };
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = slangs }));
    skcc_shader_t hlsl = skcc_shader("texcube", SKCC_SLANG_HLSL5);
    T_ASSERT(hlsl.valid);
    T_EQ_CSTR(_skcc_str_from_cstr(hlsl.vertex_func.d3d11_target), "vs_5_0");
    T_EQ_CSTR(_skcc_str_from_cstr(hlsl.fragment_func.d3d11_target), "ps_5_0");
    T_EQ_CSTR(_skcc_str_from_cstr(hlsl.attrs[1].hlsl_sem_name), "TEXCOORD");
    T_EQ_INT(hlsl.attrs[1].hlsl_sem_index, 1);
    T_ASSERT(!hlsl.attrs[1].glsl_name);
    T_EQ_INT(hlsl.uniform_blocks[1].hlsl_register_b_n, 1);
    T_ASSERT(!hlsl.uniform_blocks[0].glsl_uniforms[0].glsl_name);
    skcc_shader_t msl = skcc_shader("texcube", SKCC_SLANG_METAL_MACOS);
    T_ASSERT(api_has(msl.vertex_func.source, "#include <metal_stdlib>"));
    T_EQ_CSTR(_skcc_str_from_cstr(msl.vertex_func.entry), "main0");
    skcc_shader_t wgsl = skcc_shader("texcube", SKCC_SLANG_WGSL);
    T_ASSERT(api_has(wgsl.fragment_func.source, "@fragment"));
    T_EQ_INT(wgsl.views[0].texture.wgsl_group1_binding_n, 0);
    T_EQ_INT(wgsl.samplers[0].wgsl_group1_binding_n, 32);
    skcc_shader_t spv = skcc_shader("texcube", SKCC_SLANG_SPIRV_VK);
    T_ASSERT(!spv.vertex_func.source);
    T_ASSERT(spv.vertex_func.bytecode.size > 20);
    T_EQ_INT(((const uint32_t*)spv.vertex_func.bytecode.ptr)[0], 0x07230203);
    // the GLSL uniform names of a not flattened block
    skcc_shader_t glsl = skcc_shader("texcube", SKCC_SLANG_GLSL430);
    T_EQ_INT(glsl.uniform_blocks[1].glsl_uniforms[0].type, SKCC_UNIFORMTYPE_FLOAT4);
    T_EQ_INT(glsl.uniform_blocks[1].glsl_uniforms[1].type, SKCC_UNIFORMTYPE_FLOAT2);
    T_EQ_INT(glsl.uniform_blocks[1].glsl_uniforms[2].type, SKCC_UNIFORMTYPE_INT);
    T_EQ_INT(glsl.uniform_blocks[1].glsl_uniforms[3].type, SKCC_UNIFORMTYPE_INVALID);
    T_ASSERT(api_has(glsl.uniform_blocks[1].glsl_uniforms[1].glsl_name, ".scale"));
}

TEST(api_defines_and_no_opt) {
    api_setup();
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true }, .defines = { "RED" } }));
    skcc_shader_t s = skcc_shader("texcube", SKCC_SLANG_GLSL410);
    T_ASSERT(api_has(s.fragment_func.source, "vec4(1.0, 0.0, 0.0, 1.0)"));
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true }, .no_opt = true }));
    T_EQ_INT(skcc_num_programs(), 1);
}

TEST(api_invalid_defines) {
    // a define name goes into '#define NAME (1)': it must be an identifier
    static const struct { const char* name; const char* text; } cases[] = {
        { "A=1", "invalid define name 'A=1' (must be an identifier)" },
        { "X\n#error injected", "invalid define name 'X\\x0a#error injected' (must be an identifier)" },
        { "", "invalid define name '' (must be an identifier)" },
        { "1A", "invalid define name '1A' (must be an identifier)" },
        { "A B", "invalid define name 'A B' (must be an identifier)" },
        { "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa=",
          "invalid define name 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...' (must be an identifier)" },
    };
    api_setup();
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true }, .defines = { "RED", cases[i].name } }));
        T_EQ_INT(skcc_num_messages(), 1);
        T_EQ_CSTR(_skcc_str_from_cstr(skcc_message(0).text), cases[i].text);
        T_EQ_INT(skcc_message(0).line, 0);
    }
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true }, .defines = { "_RED_2", "b" } }));
}

TEST(api_errors) {
    api_setup();
    const char* bad = "@vs vs\nvoid main() { gl_Position = foo; }\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n";
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = bad, .source_path = "dir/bad.glsl", .slangs = { .glsl410 = true } }));
    T_ASSERT(skcc_num_messages() >= 1);
    skcc_message_t m = skcc_message(0);
    T_EQ_INT(m.type, SKCC_MESSAGETYPE_ERROR);
    T_EQ_CSTR(_skcc_str_from_cstr(m.path), "dir/bad.glsl");
    T_EQ_INT(m.line, 2);
    T_ASSERT(m.column > 0);
    T_ASSERT(api_has(m.text, "foo"));
    // compile messages are not logged
    T_EQ_INT(api_num_logged, 0);
    T_ASSERT(!skcc_message(-1).text);
    T_ASSERT(!skcc_message(skcc_num_messages()).text);
    // an error is reported once, not once per language family (as sokol-shdc)
    const skcc_slangs_t all = { .glsl430 = true, .hlsl5 = true, .metal_macos = true, .wgsl = true, .spirv_vk = true };
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = bad, .slangs = all }));
    T_EQ_INT(skcc_num_messages(), 1);
    // an error in one family only is still reported
    const char* bad_msl = "@vs vs\nvoid main() {\n#if defined(SOKOL_MSL)\n gl_Position = foo;\n#else\n gl_Position = vec4(0.0);\n#endif\n}\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n";
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = bad_msl, .slangs = all }));
    T_EQ_INT(skcc_num_messages(), 1);
    T_EQ_INT(skcc_message(0).line, 4);
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = bad_msl, .slangs = { .glsl430 = true, .hlsl5 = true } }));
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = bad, .source_path = "dir/bad.glsl", .slangs = { .glsl410 = true } }));
    // no results after a failed compile
    T_EQ_INT(skcc_num_programs(), 0);
    T_ASSERT(!skcc_shader("p", SKCC_SLANG_GLSL410).valid);
    // no target language
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = api_src }));
    T_ASSERT(api_has(skcc_message(0).text, "no target shader language"));
    // a message without a source location has the path "<skcc>"
    T_EQ_CSTR(_skcc_str_from_cstr(skcc_message(0).path), "<skcc>");
    T_EQ_INT(skcc_message(0).line, 0);
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = false } }));
    T_ASSERT(api_has(skcc_message(0).text, "no target shader language"));
    // no source
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .slangs = { .glsl410 = true } }));
    T_EQ_INT(skcc_num_messages(), 1);
    T_ASSERT(api_has(skcc_message(0).text, "no source"));
    T_EQ_CSTR(_skcc_str_from_cstr(skcc_message(0).path), "<skcc>");
}

TEST(api_too_many_errors) {
    api_setup();
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nvoid main() {\n");
    for (int i = 0; i < 60; i++) {
        _skcc_sb_printf(&sb, "    x%d = 1.0;\n", i);
    }
    _skcc_sb_puts(&sb, "    gl_Position = vec4(0.0);\n}\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = sb.buf, .slangs = { .glsl410 = true } }));
    T_EQ_INT(skcc_num_messages(), 51);
    for (int i = 0; i < 50; i++) {
        T_EQ_INT(skcc_message(i).type, SKCC_MESSAGETYPE_ERROR);
        T_ASSERT(skcc_message(i).line > 0);
    }
    skcc_message_t last = skcc_message(50);
    T_EQ_INT(last.type, SKCC_MESSAGETYPE_ERROR);
    T_EQ_INT(last.line, 0);
    T_EQ_CSTR(_skcc_str_from_cstr(last.path), "<skcc>");
    T_ASSERT(api_has(last.text, "too many errors (60), only the first 50 are listed"));
}

TEST(api_backend_error_once) {
    // a backend error with the same text and line in each language is reported once
    api_setup();
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nin float a;\nfloat f0(float x) { return x * 1.5; }\n");
    for (int i = 1; i < 70; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { if (x > 0.0) { return f%d(x) + 1.0; } return 0.0; }\n", i, i - 1);
    }
    _skcc_sb_puts(&sb, "void main() { gl_Position = vec4(f69(a)); }\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    const skcc_slangs_t langs = { .glsl410 = true, .glsl300es = true, .hlsl5 = true, .metal_macos = true, .metal_ios = true, .wgsl = true };
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = sb.buf, .slangs = langs }));
    T_EQ_INT(skcc_num_messages(), 1);
    T_ASSERT(api_has(skcc_message(0).text, "control flow nesting is too deep in function 'main'"));
    T_EQ_INT(skcc_message(0).line, 73);
}

// GL has one glsl_uniforms[] item per member of a block that is not flattened
static const char* api_ub_members_src(int num_floats) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "@vs vs\nlayout(binding=0) uniform vs_params {\n    int i0;\n");
    for (int i = 0; i < num_floats; i++) {
        _skcc_sb_printf(&sb, "    float f%d;\n", i);
    }
    _skcc_sb_puts(&sb, "} ub;\nvoid main() { gl_Position = vec4(ub.f0 * float(ub.i0)); }\n@end\n");
    _skcc_sb_puts(&sb, "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n");
    return sb.buf;
}

TEST(api_gl_uniform_members) {
    api_setup();
    // 16 members: ok
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_ub_members_src(15), .slangs = { .glsl410 = true } }));
    skcc_shader_t s = skcc_shader("p", SKCC_SLANG_GLSL410);
    T_EQ_CSTR(_skcc_str_from_cstr(s.uniform_blocks[0].glsl_uniforms[15].glsl_name), "ub.f14");
    // 17 members: error for GLSL
    const char* src = api_ub_members_src(16);
    T_ASSERT(!skcc_compile(&(skcc_compile_desc_t){ .source = src, .slangs = { .glsl300es = true, .metal_macos = true } }));
    T_EQ_INT(skcc_num_messages(), 1);
    skcc_message_t m = skcc_message(0);
    T_EQ_INT(m.line, 2);
    T_ASSERT(api_has(m.text, "uniform block 'vs_params': too many members for GLSL (17, maximum is 16)"));
    // no limit in the other languages
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = src, .slangs = { .metal_macos = true, .hlsl5 = true, .wgsl = true } }));
}

TEST(api_cached_results) {
    api_setup();
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true } }));
    const char* name = skcc_program_name(0);
    skcc_shader_t s0 = skcc_shader("texcube", SKCC_SLANG_GLSL410);
    // later calls return the same strings and do not allocate
    const size_t total = _skcc.job.arena.total;
    T_ASSERT(skcc_program_name(0) == name);
    skcc_shader_t s1 = skcc_shader("texcube", SKCC_SLANG_GLSL410);
    T_ASSERT(s1.valid);
    T_ASSERT(s1.label == s0.label);
    T_ASSERT(s1.uniform_blocks[1].glsl_uniforms[0].glsl_name == s0.uniform_blocks[1].glsl_uniforms[0].glsl_name);
    T_ASSERT(0 == memcmp(&s0, &s1, sizeof(s0)));
    T_ASSERT(_skcc.job.arena.total == total);
}

static const char* api_include_cb(const char* path, void* user_data) {
    if (0 != strcmp((const char*)user_data, "user")) {
        test_failf(__FILE__, __LINE__, "include: wrong user_data");
        return 0;
    }
    if (0 == strcmp(path, "shaders/common.glsl")) {
        return "@block common\nvec4 tint() { return vec4(0.5); }\n@end\n";
    }
    return 0;
}

TEST(api_include) {
    api_setup();
    const char* src =
        "@include common.glsl\n"
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\n@include_block common\nout vec4 c;\nvoid main() { c = tint(); }\n@end\n"
        "@program p vs fs\n";
    skcc_compile_desc_t desc = {
        .source = src,
        .source_path = "shaders/main.glsl",
        .slangs = { .glsl410 = true },
        .include = { .func = api_include_cb, .user_data = (void*)"user" },
    };
    T_ASSERT(skcc_compile(&desc));
    T_ASSERT(api_has(skcc_shader("p", SKCC_SLANG_GLSL410).fragment_func.source, "0.5"));
    // without the callback @include is an error
    desc.include.func = 0;
    T_ASSERT(!skcc_compile(&desc));
    T_ASSERT(skcc_num_messages() >= 1);
}

TEST(api_allocator) {
    if (skcc_isvalid()) {
        skcc_shutdown();
    }
    api_num_allocs = 0;
    api_num_frees = 0;
    skcc_setup(&(skcc_desc_t){ .allocator = { .alloc_fn = api_alloc, .free_fn = api_free } });
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .glsl410 = true } }));
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = { .metal_macos = true } }));
    skcc_shutdown();
    T_ASSERT(api_num_allocs > 0);
    T_EQ_INT(api_num_frees, api_num_allocs);
}

#if defined(SKCC_SOKOL_GLUE)
TEST(api_sokol_glue) {
    api_setup();
    skcc_slangs_t slangs = { .glsl410 = true, .glsl430 = true, .metal_macos = true, .spirv_vk = true };
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = api_src, .slangs = slangs }));
    // GLCORE: the first slang (as the sokol-shdc header)
    const sg_shader_desc* gl = skcc_shader_desc("texcube", SG_BACKEND_GLCORE);
    T_ASSERT(gl);
    T_ASSERT(api_has(gl->vertex_func.source, "#version 410"));
    T_ASSERT(gl == skcc_shader_desc("texcube", SG_BACKEND_GLCORE));
    T_EQ_CSTR(_skcc_str_from_cstr(gl->label), "mod_texcube_shader");
    T_EQ_INT(gl->attrs[0].base_type, SG_SHADERATTRBASETYPE_FLOAT);
    T_EQ_CSTR(_skcc_str_from_cstr(gl->attrs[1].glsl_name), "texcoord0");
    T_EQ_INT(gl->uniform_blocks[0].stage, SG_SHADERSTAGE_VERTEX);
    T_EQ_INT(gl->uniform_blocks[0].layout, SG_UNIFORMLAYOUT_STD140);
    T_EQ_INT(gl->uniform_blocks[0].size, 64);
    T_EQ_INT(gl->uniform_blocks[0].glsl_uniforms[0].type, SG_UNIFORMTYPE_FLOAT4);
    T_EQ_INT(gl->views[0].texture.stage, SG_SHADERSTAGE_FRAGMENT);
    T_EQ_INT(gl->views[0].texture.image_type, SG_IMAGETYPE_2D);
    T_EQ_INT(gl->views[0].texture.sample_type, SG_IMAGESAMPLETYPE_FLOAT);
    T_EQ_INT(gl->samplers[0].sampler_type, SG_SAMPLERTYPE_FILTERING);
    T_EQ_CSTR(_skcc_str_from_cstr(gl->texture_sampler_pairs[0].glsl_name), "tex_smp");
    const sg_shader_desc* mtl = skcc_shader_desc("texcube", SG_BACKEND_METAL_MACOS);
    T_ASSERT(mtl);
    T_EQ_CSTR(_skcc_str_from_cstr(mtl->fragment_func.entry), "main0");
    const sg_shader_desc* vk = skcc_shader_desc("texcube", SG_BACKEND_VULKAN);
    T_ASSERT(vk && vk->vertex_func.bytecode.ptr && (vk->vertex_func.bytecode.size > 20));
    // not compiled, not found
    T_ASSERT(!skcc_shader_desc("texcube", SG_BACKEND_D3D11));
    T_ASSERT(!skcc_shader_desc("texcube", SG_BACKEND_METAL_IOS));
    T_ASSERT(!skcc_shader_desc("other", SG_BACKEND_GLCORE));
}

TEST(api_sokol_storage) {
    api_setup();
    const char* src =
        "@cs cs\n"
        "layout(local_size_x=64) in;\n"
        "struct particle { vec4 pos; };\n"
        "layout(binding=0) buffer cs_ssbo { particle prt[]; };\n"
        "layout(binding=1, rgba8) uniform writeonly image2D img;\n"
        "void main() { uint i = gl_GlobalInvocationID.x; prt[i].pos += vec4(1.0); imageStore(img, ivec2(0), vec4(1.0)); }\n"
        "@end\n"
        "@program sim cs\n";
    T_ASSERT(skcc_compile(&(skcc_compile_desc_t){ .source = src, .slangs = { .metal_macos = true, .glsl430 = true } }));
    const sg_shader_desc* d = skcc_shader_desc("sim", SG_BACKEND_METAL_MACOS);
    T_ASSERT(d && d->compute_func.source);
    T_EQ_INT(d->mtl_threads_per_threadgroup.x, 64);
    T_EQ_INT(d->views[0].storage_buffer.stage, SG_SHADERSTAGE_COMPUTE);
    T_ASSERT(!d->views[0].storage_buffer.readonly);
    T_EQ_INT(d->views[1].storage_image.stage, SG_SHADERSTAGE_COMPUTE);
    T_EQ_INT(d->views[1].storage_image.access_format, SG_PIXELFORMAT_RGBA8);
    T_ASSERT(d->views[1].storage_image.writeonly);
    const sg_shader_desc* gl = skcc_shader_desc("sim", SG_BACKEND_GLCORE);
    T_ASSERT(gl);
    T_EQ_INT(gl->views[0].storage_buffer.glsl_binding_n, 0);
    T_EQ_INT(gl->mtl_threads_per_threadgroup.x, 0);
}
#endif

// the output does not depend on the C locale of the host app (decimal separator)
TEST(api_locale) {
    if (!setlocale(LC_NUMERIC, "de_DE.UTF-8") && !setlocale(LC_NUMERIC, "de_DE")) {
        return;     // no German locale on this system
    }
    api_setup();
    static const char* src =
        "@vs vs\nin vec4 position;\nvoid main() { gl_Position = position * 0.5; }\n@end\n"
        "@fs fs\nlayout(binding=0) uniform fs_params { float s; };\nout vec4 frag_color;\n"
        "void main() { frag_color = vec4(0.25, 1.5, 1e-5, 1.0) * s; }\n@end\n"
        "@program p vs fs\n";
    bool ok = skcc_compile(&(skcc_compile_desc_t){ .source = src, .slangs = { .glsl430 = true, .hlsl5 = true, .metal_macos = true, .wgsl = true } });
    setlocale(LC_NUMERIC, "C");
    T_ASSERT(ok);
    const skcc_slang_t slangs[] = { SKCC_SLANG_GLSL430, SKCC_SLANG_HLSL5, SKCC_SLANG_METAL_MACOS, SKCC_SLANG_WGSL };
    for (int i = 0; i < 4; i++) {
        skcc_shader_t sh = skcc_shader("p", slangs[i]);
        T_ASSERT(api_has(sh.vertex_func.source, "0.5"));
        T_ASSERT(api_has(sh.fragment_func.source, "0.25"));
        T_ASSERT(api_has(sh.fragment_func.source, "1.5"));
        T_ASSERT(api_has(sh.fragment_func.source, "1e-05"));
        T_ASSERT(!api_has(sh.vertex_func.source, "0,5"));
        T_ASSERT(!api_has(sh.fragment_func.source, "1,5"));
    }
}

void suite_skcc_api(void) {
    RUN(api_compile_glsl);
    RUN(api_compile_all_families);
    RUN(api_defines_and_no_opt);
    RUN(api_invalid_defines);
    RUN(api_errors);
    RUN(api_too_many_errors);
    RUN(api_backend_error_once);
    RUN(api_gl_uniform_members);
    RUN(api_cached_results);
    RUN(api_include);
    RUN(api_allocator);
    RUN(api_locale);
#if defined(SKCC_SOKOL_GLUE)
    RUN(api_sokol_glue);
    RUN(api_sokol_storage);
#endif
    // back to the default setup of main.c
    if (skcc_isvalid()) {
        skcc_shutdown();
    }
    test_skcc_setup();
}
