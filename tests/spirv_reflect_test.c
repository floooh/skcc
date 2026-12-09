// LLM maintained
// Reflection tests, see doc/spec/06-reflection.md.
#include "test.h"
#include "pipe.h"


#define REFLECT(src) T_EQ_CSTR(pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_REFLECT), "")
#define REFLECT_ERR(src, err) T_EQ_CSTR(pipe_run(&tp, src, _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_REFLECT), err)

static const char* reflect_texcube_src =
    "@vs vs\n"
    "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
    "in vec4 pos;\n"
    "in vec4 color0;\n"
    "in vec2 texcoord0;\n"
    "out vec4 color;\n"
    "out vec2 uv;\n"
    "void main() { gl_Position = mvp * pos; color = color0; uv = texcoord0 * 5.0; }\n"
    "@end\n"
    "@fs fs\n"
    "layout(binding=0) uniform texture2D tex;\n"
    "layout(binding=0) uniform sampler smp;\n"
    "in vec4 color;\n"
    "in vec2 uv;\n"
    "out vec4 frag_color;\n"
    "void main() { frag_color = texture(sampler2D(tex, smp), uv) * color; }\n"
    "@end\n"
    "@program texcube vs fs\n";

TEST(reflect_texcube) {
    REFLECT(reflect_texcube_src);
    const _skcc_refl_program_t* prog = pipe_program(&tp, "texcube");
    T_ASSERT(prog);
    const _skcc_refl_stage_t* vs = prog->stages[_SKCC_STAGE_VS];
    const _skcc_refl_stage_t* fs = prog->stages[_SKCC_STAGE_FS];
    T_ASSERT(vs && fs && !prog->stages[_SKCC_STAGE_CS]);
    // vertex inputs by location
    T_EQ_CSTR(vs->inputs[0].name, "pos");
    T_EQ_INT(vs->inputs[0].slot, 0);
    T_EQ_INT(vs->inputs[0].type.rows, 4);
    T_EQ_CSTR(vs->inputs[2].name, "texcoord0");
    T_EQ_INT(vs->inputs[2].type.rows, 2);
    T_EQ_INT(vs->inputs[3].slot, -1);
    // uniform block
    T_EQ_INT(prog->bindings.ubs.len, 1);
    const _skcc_refl_ub_t* ub = &prog->bindings.ubs.items[0];
    T_EQ_CSTR(ub->name, "vs_params");
    T_EQ_INT(ub->stage, _SKCC_STAGE_VS);
    T_EQ_INT(ub->slot, 0);
    T_ASSERT(ub->flattened);
    T_EQ_INT(ub->layout.size, 64);
    T_EQ_INT(ub->layout.num_items, 1);
    T_EQ_CSTR(ub->layout.items[0].name, "mvp");
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_refl_type_glsl(&ub->layout.items[0])), "mat4");
    // texture, sampler and pair
    T_EQ_INT(prog->bindings.textures.len, 1);
    const _skcc_refl_texture_t* tex = &prog->bindings.textures.items[0];
    T_EQ_CSTR(tex->name, "tex");
    T_EQ_INT(tex->stage, _SKCC_STAGE_FS);
    T_EQ_INT(tex->type, _SKCC_REFL_IMAGE_2D);
    T_EQ_INT(tex->sample_type, _SKCC_SAMPLE_TYPE_FLOAT);
    T_EQ_INT(prog->bindings.samplers.len, 1);
    T_EQ_INT(prog->bindings.samplers.items[0].type, _SKCC_SAMPLER_TYPE_FILTERING);
    T_EQ_INT(prog->bindings.pairs.len, 1);
    const _skcc_refl_pair_t* pair = &prog->bindings.pairs.items[0];
    T_EQ_CSTR(pair->name, "tex_smp");
    T_ASSERT(!pair->shadow);
    T_ASSERT(_skcc_refl_find_pair(&fs->bindings, pair->tex_var, pair->smp_var) != 0);
    // fragment outputs
    T_EQ_INT(fs->max_fs_output, 0);
}

TEST(reflect_missing_binding) {
    REFLECT_ERR(
        "@vs vs\n"
        "uniform params { vec4 a; };\n"
        "void main() { gl_Position = a; }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n",
        "'binding' : uniform/buffer blocks require layout(binding=X)");
    T_EQ_INT(tp.diag.msgs.items[0].loc.line, 2);
    T_EQ_INT(tp.diag.msgs.items[0].loc.col, 0);
    REFLECT_ERR(
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\n"
        "uniform texture2D tex;\n"
        "layout(binding=0) uniform sampler smp;\n"
        "out vec4 c;\n"
        "void main() { c = texture(sampler2D(tex, smp), vec2(0.0)); }\n"
        "@end\n"
        "@program p vs fs\n",
        "'binding' : sampler/texture/image requires layout(binding=X)");
    T_EQ_INT(tp.diag.num_errors, 1);
}

TEST(reflect_shadow_pair) {
    REFLECT(
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D shadow_map;\n"
        "layout(binding=0) uniform samplerShadow smp;\n"
        "out vec4 c;\n"
        "void main() { c = vec4(texture(sampler2DShadow(shadow_map, smp), vec3(0.5))); }\n"
        "@end\n"
        "@program p vs fs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_EQ_INT(prog->bindings.pairs.len, 1);
    T_ASSERT(prog->bindings.pairs.items[0].shadow);
    T_EQ_INT(prog->bindings.samplers.items[0].type, _SKCC_SAMPLER_TYPE_COMPARISON);
    T_EQ_INT(prog->bindings.textures.items[0].sample_type, _SKCC_SAMPLE_TYPE_DEPTH);
}

TEST(reflect_flatten_rules) {
    REFLECT(
        "@vs vs\n"
        "layout(binding=0) uniform floats { vec4 a; mat4 m; float f; };\n"
        "layout(binding=1) uniform ints { ivec4 i; int j; };\n"
        "layout(binding=2) uniform mixed { vec4 b; int k; };\n"
        "void main() { gl_Position = a * m * f + vec4(i) * float(j) + b * float(k); }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_EQ_INT(prog->bindings.ubs.len, 3);
    T_ASSERT(prog->bindings.ubs.items[0].flattened);
    T_ASSERT(prog->bindings.ubs.items[1].flattened);
    T_ASSERT(!prog->bindings.ubs.items[2].flattened);
    T_EQ_INT(prog->bindings.ubs.items[0].layout.size, 84);
}

TEST(reflect_used_only) {
    // a declared but unused texture is not reflected
    REFLECT(
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D used;\n"
        "layout(binding=1) uniform texture2D unused;\n"
        "layout(binding=0) uniform sampler smp;\n"
        "out vec4 c;\n"
        "void main() { c = texture(sampler2D(used, smp), vec2(0.0)); }\n"
        "@end\n"
        "@program p vs fs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_EQ_INT(prog->bindings.textures.len, 1);
    T_EQ_CSTR(prog->bindings.textures.items[0].name, "used");
}

TEST(reflect_tags) {
    REFLECT(
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\n"
        "@image_sample_type tex unfilterable_float\n"
        "@sampler_type smp nonfiltering\n"
        "layout(binding=0) uniform texture2D tex;\n"
        "layout(binding=0) uniform sampler smp;\n"
        "out vec4 c;\n"
        "void main() { c = texture(sampler2D(tex, smp), vec2(0.0)); }\n"
        "@end\n"
        "@program p vs fs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_EQ_INT(prog->bindings.textures.items[0].sample_type, _SKCC_SAMPLE_TYPE_UNFILTERABLE_FLOAT);
    T_EQ_INT(prog->bindings.samplers.items[0].type, _SKCC_SAMPLER_TYPE_NONFILTERING);
}

TEST(reflect_storage_buffer) {
    REFLECT(
        "@vs vs\n"
        "struct item { vec4 pos; vec2 uv; };\n"
        "layout(binding=0) readonly buffer items { item data[]; };\n"
        "void main() { gl_Position = data[gl_VertexIndex].pos; }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_EQ_INT(prog->bindings.sbufs.len, 1);
    const _skcc_refl_sbuf_t* sb = &prog->bindings.sbufs.items[0];
    T_EQ_CSTR(sb->name, "items");
    T_ASSERT(sb->readonly);
    T_EQ_INT(sb->layout.num_items, 1);
    T_EQ_CSTR(sb->layout.items[0].struct_name, "item");
    T_EQ_INT(sb->layout.items[0].size, 32);
    T_EQ_INT(tp.refl.sbuf_structs.len, 1);
}

TEST(reflect_storage_image_access) {
    // an image without reads is writeonly, as the sokol-shdc reflection
    REFLECT(
        "@cs cs\n"
        "layout(local_size_x=8, local_size_y=8) in;\n"
        "layout(binding=1, rgba8) uniform image2D img_w;\n"
        "layout(binding=2, r32f) uniform image2D img_rw;\n"
        "layout(binding=3, rgba8) uniform writeonly image2D img_wo;\n"
        "layout(binding=4, r32ui) uniform uimage2D img_a;\n"
        "layout(binding=5, rgba8) uniform image2D img_size;\n"
        "void main() {\n"
        "    ivec2 p = ivec2(gl_GlobalInvocationID.xy) + imageSize(img_size);\n"
        "    imageStore(img_w, p, vec4(0.5));\n"
        "    imageStore(img_wo, p, vec4(1.0));\n"
        "    imageStore(img_rw, p, imageLoad(img_rw, p + 1));\n"
        "    imageAtomicAdd(img_a, p, 1u);\n"
        "}\n"
        "@end\n"
        "@program p cs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "p");
    T_ASSERT(prog);
    T_EQ_INT(prog->bindings.simgs.len, 5);
    static const struct { const char* name; bool writeonly; } exp[] = {
        { "img_w", true }, { "img_rw", false }, { "img_wo", true }, { "img_a", false }, { "img_size", true },
    };
    for (int i = 0; i < _SKCC_COUNTOF(exp); i++) {
        bool found = false;
        for (int k = 0; k < prog->bindings.simgs.len; k++) {
            const _skcc_refl_simg_t* si = &prog->bindings.simgs.items[k];
            if (_skcc_str_eq(si->name, _skcc_str_from_cstr(exp[i].name))) {
                found = true;
                T_EQ_INT(si->writeonly, exp[i].writeonly);
            }
        }
        T_ASSERT(found);
    }
}

TEST(reflect_errors) {
    static const struct { const char* src; const char* err; } cases[] = {
        {
            // sokol_gfx: one vertex attribute per location
            "@vs vs\nin vec4 pos;\nin mat4 xform;\nvoid main() { gl_Position = xform * pos; }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "vertex input 'xform': arrays and matrices are not supported as vertex attributes",
        },
        {
            "@vs vs\nin vec4 pos[2];\nvoid main() { gl_Position = pos[0] + pos[1]; }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "vertex input 'pos': arrays and matrices are not supported as vertex attributes",
        },
        {
            "@vs vs\nin vec4 pos;\nin mat2 ms[2];\nvoid main() { gl_Position = pos + vec4(ms[0][0], ms[1][1]); }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "vertex input 'ms': arrays and matrices are not supported as vertex attributes",
        },
        {
            // sokol_gfx has no readonly storage images: declared or never written
            "@cs cs\nlayout(local_size_x=32) in;\n"
            "layout(binding=0, rgba8) uniform readonly image2D img;\n"
            "layout(binding=1) buffer b { vec4 x[]; };\n"
            "void main() { x[0] = imageLoad(img, ivec2(0)); }\n@end\n@program p cs\n",
            "storage image 'img': storage images cannot be readonly (use regular textures instead)",
        },
        {
            "@cs cs\nlayout(local_size_x=32) in;\n"
            "layout(binding=0, r32f) uniform image2D img;\n"
            "layout(binding=1) buffer b { vec4 x[]; };\n"
            "void main() { x[0] = imageLoad(img, ivec2(0)); }\n@end\n@program p cs\n",
            "storage image 'img': storage images cannot be readonly, the shader never writes it (use regular textures instead)",
        },
        {
            "@vs vs\n"
            "layout(binding=0) uniform a { vec4 x; };\n"
            "layout(binding=0) uniform b { vec4 y; };\n"
            "void main() { gl_Position = x + y; }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "Uniform blocks b and a can't have the same binding 0",
        },
        {
            "@vs vs\n"
            "layout(binding=0) uniform a { vec4 x; bool b; };\n"
            "void main() { gl_Position = x; }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "uniform block 'a': uniform blocks can only contain float or int base types",
        },
        {
            "@vs vs\n"
            "layout(binding=0) buffer b { vec4 x[]; };\n"
            "void main() { gl_Position = x[0]; }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "storage buffer 'b': must contain exactly one flexible array of a struct",
        },
        {
            "@vs vs\nout vec4 a;\nvoid main() { gl_Position = vec4(0.0); a = vec4(1.0); }\n@end\n"
            "@fs fs\nin vec4 b;\nout vec4 c;\nvoid main() { c = b; }\n@end\n@program p vs fs\n",
            "outputs of vs 'vs' don't match inputs of fs 'fs' for attr #0 (vs=a,fs=b)",
        },
        {
            // interface blocks match by the block name
            "@vs vs\nout Blk { vec4 c; } vo;\nvoid main() { gl_Position = vec4(0.0); vo.c = vec4(1.0); }\n@end\n"
            "@fs fs\nin Blk2 { vec4 c; } vo;\nout vec4 c;\nvoid main() { c = vo.c; }\n@end\n@program p vs fs\n",
            "outputs of vs 'vs' don't match inputs of fs 'fs' for attr #0 (vs=Blk,fs=Blk2)",
        },
        {
            // two pairs with the same name "a_b_c"
            "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
            "@fs fs\n"
            "layout(binding=0) uniform texture2D a_b;\nlayout(binding=1) uniform texture2D a;\n"
            "layout(binding=0) uniform sampler c;\nlayout(binding=1) uniform sampler b_c;\n"
            "out vec4 o;\n"
            "void main() { o = texture(sampler2D(a_b, c), vec2(0.0)) + texture(sampler2D(a, b_c), vec2(0.0)); }\n"
            "@end\n@program p vs fs\n",
            "conflicting texture-sampler definition found for 'a_b_c'",
        },
        {
            "@cs cs\nlayout(local_size_x=7) in;\nvoid main() { }\n@end\n@program p cs\n",
            "compute shader (local_size_x * local_size_y * local_size_z) must be a multiple of 32",
        },
        {
            // sokol_gfx limits of the stage interface (SG_MAX_VERTEX_ATTRIBUTES,
            // SG_MAX_COLOR_ATTACHMENTS, 16 reflection slots)
            "@vs vs\nlayout(location=0) in vec4 pos;\nlayout(location=20) in vec4 extra;\n"
            "void main() { gl_Position = pos + extra; }\n@end\n"
            "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "vertex input 'extra': location 20 is too large (max 15)",
        },
        {
            "@vs vs\nlayout(location=17) out vec4 v;\nvoid main() { gl_Position = vec4(0.0); v = vec4(1.0); }\n@end\n"
            "@fs fs\nlayout(location=17) in vec4 v;\nout vec4 c;\nvoid main() { c = v; }\n@end\n@program p vs fs\n",
            "stage output 'v': location 17 is too large (max 15)",
        },
        {
            "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
            "@fs fs\nlayout(location=16) in vec4 v;\nout vec4 c;\nvoid main() { c = v; }\n@end\n@program p vs fs\n",
            "stage input 'v': location 16 is too large (max 15)",
        },
        {
            "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
            "@fs fs\nlayout(location=8) out vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
            "fragment output 'c': location 8 is too large (max 7)",
        },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        REFLECT_ERR(cases[i].src, cases[i].err);
    }
}

// the highest locations that sokol_gfx allows
TEST(reflect_location_limits) {
    REFLECT("@vs vs\nlayout(location=15) in vec4 pos;\nlayout(location=15) out vec4 v;\n"
        "void main() { gl_Position = pos; v = pos; }\n@end\n"
        "@fs fs\nlayout(location=15) in vec4 v;\nlayout(location=7) out vec4 c;\nvoid main() { c = v; }\n@end\n@program p vs fs\n");
}

// interface blocks: the vs outputs and fs inputs match by the block name, not
// the instance name (SPIRV-Cross resource name, as sokol-shdc)
TEST(reflect_interface_block_names) {
    T_EQ_CSTR(pipe_run(&tp,
        "@vs vs\nin vec4 pos;\nout Blk { flat int x; vec4 c; } vo;\nout vec4 color;\n"
        "void main() { gl_Position = pos; vo.x = 1; vo.c = pos; color = pos; }\n@end\n"
        "@fs fs\nin Blk { flat int x; vec4 c; } fi;\nin vec4 color;\nout vec4 frag_color;\n"
        "void main() { frag_color = color * float(fi.x) + fi.c; }\n@end\n@program p vs fs\n",
        0, PIPE_REFLECT), "");
    const _skcc_refl_program_t* p = pipe_program(&tp, "p");
    T_ASSERT(p);
    T_EQ_CSTR(p->stages[_SKCC_STAGE_VS]->outputs[0].name, "Blk");
    T_EQ_CSTR(p->stages[_SKCC_STAGE_FS]->inputs[0].name, "Blk");
    T_EQ_CSTR(p->stages[_SKCC_STAGE_FS]->inputs[2].name, "color");     // the block has locations 0 and 1
}

// programs come in name order, like sokol-shdc
// the merge of programs compares what sokol-shdc compares: no member names,
// no storage image writeonly (probably an oversight in sokol-shdc, see
// 06-reflection.md)
TEST(reflect_merge_as_shdc) {
    REFLECT(
        "@vs vs1\nlayout(binding=0) uniform params { vec4 a; };\nvoid main() { gl_Position = a; }\n@end\n"
        "@vs vs2\nlayout(binding=0) uniform params { vec4 b; };\nvoid main() { gl_Position = b; }\n@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@cs cs1\nlayout(local_size_x=32) in;\nlayout(binding=0, r32f) uniform image2D img;\n"
        "void main() { imageStore(img, ivec2(0), vec4(1.0)); }\n@end\n"
        "@cs cs2\nlayout(local_size_x=32) in;\nlayout(binding=0, r32f) uniform image2D img;\n"
        "void main() { imageStore(img, ivec2(0), imageLoad(img, ivec2(1))); }\n@end\n"
        "@program p1 vs1 fs\n@program p2 vs2 fs\n@program c1 cs1\n@program c2 cs2\n");
    T_EQ_INT(tp.refl.programs.len, 4);
    // the first definition wins
    T_EQ_INT(tp.refl.bindings.ubs.len, 1);
    T_EQ_CSTR(tp.refl.bindings.ubs.items[0].layout.items[0].name, "a");
    T_EQ_INT(tp.refl.bindings.simgs.len, 1);
    T_ASSERT(tp.refl.bindings.simgs.items[0].writeonly);
    // a different member type is still a conflict
    T_EQ_CSTR(pipe_run(&tp,
        "@vs vs1\nlayout(binding=0) uniform params { vec4 a; };\nvoid main() { gl_Position = a; }\n@end\n"
        "@vs vs2\nlayout(binding=0) uniform params { ivec4 a; };\nvoid main() { gl_Position = vec4(a); }\n@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p1 vs1 fs\n@program p2 vs2 fs\n",
        _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410), PIPE_REFLECT), "conflicting uniform block definitions found for 'params'");
}

TEST(reflect_program_order) {
    REFLECT(
        "@vs vs\n"
        "in vec4 pos;\n"
        "void main() { gl_Position = pos; }\n"
        "@end\n"
        "@fs fs\n"
        "out vec4 frag_color;\n"
        "void main() { frag_color = vec4(1.0); }\n"
        "@end\n"
        "@program zeta vs fs\n"
        "@program alpha vs fs\n"
        "@program mid vs fs\n");
    T_EQ_INT(tp.refl.programs.len, 3);
    T_EQ_CSTR(tp.refl.programs.items[0].name, "alpha");
    T_EQ_CSTR(tp.refl.programs.items[1].name, "mid");
    T_EQ_CSTR(tp.refl.programs.items[2].name, "zeta");
    T_ASSERT(tp.refl.programs.items[0].stages[_SKCC_STAGE_VS] != 0);
}

// SPIRV-Cross reserved names get a '_' prefix like in sokol-shdc
TEST(reflect_reserved_names) {
    REFLECT(
        "@vs vs\n"
        "layout(binding=0) uniform vs_params { vec4 min; vec4 filter_x; };\n"
        "in vec4 position;\n"
        "in vec4 normalize;\n"
        "out vec4 mix;\n"
        "void main() { gl_Position = position + min + normalize; mix = filter_x; }\n"
        "@end\n"
        "@fs fs\n"
        "struct sign { vec4 max; };\n"
        "layout(binding=0) readonly buffer sb { sign items[]; };\n"
        "in vec4 mix;\n"
        "out vec4 frag_color;\n"
        "void main() { frag_color = mix + items[0].max; }\n"
        "@end\n"
        "@program kw vs fs\n");
    const _skcc_refl_program_t* prog = pipe_program(&tp, "kw");
    T_ASSERT(prog);
    const _skcc_refl_stage_t* vs = prog->stages[_SKCC_STAGE_VS];
    T_EQ_CSTR(vs->inputs[0].name, "position");
    T_EQ_CSTR(vs->inputs[1].name, "_normalize");
    T_EQ_CSTR(vs->outputs[0].name, "_mix");
    const _skcc_refl_ub_t* ub = &prog->bindings.ubs.items[0];
    T_EQ_CSTR(ub->layout.items[0].name, "_min");
    T_EQ_CSTR(ub->layout.items[1].name, "filter_x");
    T_EQ_CSTR(prog->bindings.sbufs.items[0].layout.items[0].items[0].name, "_max");
    T_EQ_CSTR(prog->bindings.sbufs.items[0].layout.items[0].struct_name, "_sign");
    // block names are not renamed (the bindings are found by the source name)
    REFLECT(
        "@vs vs\n"
        "layout(binding=0) uniform sign { vec4 pos; };\n"
        "void main() { gl_Position = pos; }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n");
    T_EQ_CSTR(pipe_program(&tp, "p")->bindings.ubs.items[0].name, "sign");
}

// resource errors point at the declaration, not at the snippet
TEST(reflect_error_line) {
    REFLECT_ERR(
        "@vs vs\n"
        "void main() { gl_Position = vec4(1.0); }\n"
        "@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform sampler smp;\n"
        "layout(binding=0) uniform texture2D textures[4];\n"
        "out vec4 c;\n"
        "void main() { c = texture(sampler2D(textures[1], smp), vec2(0.0)); }\n"
        "@end\n"
        "@program p vs fs\n",
        "'textures': arrays of textures, samplers or images are not supported");
    T_EQ_INT(tp.diag.msgs.items[0].loc.line, 6);
}

// interface errors point at the declaration of the variable or block
TEST(reflect_interface_error_loc) {
    REFLECT_ERR(
        "@vs vs\n"
        "in vec4 pos;\n"
        "in mat4 xform;\n"
        "void main() { gl_Position = xform * pos; }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
        "vertex input 'xform': arrays and matrices are not supported as vertex attributes");
    T_EQ_INT(tp.diag.msgs.items[0].loc.line, 3);
    REFLECT_ERR(
        "@vs vs\n"
        "in vec4 pos;\n"
        "layout(location=20) out Blk { vec4 v; } vo;\n"
        "void main() { gl_Position = pos; vo.v = pos; }\n"
        "@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program p vs fs\n",
        "stage output 'Blk': location 20 is too large (max 15)");
    T_EQ_INT(tp.diag.msgs.items[0].loc.line, 3);
}

void suite_spirv_reflect(void) {
    RUN(reflect_texcube);
    RUN(reflect_missing_binding);
    RUN(reflect_shadow_pair);
    RUN(reflect_flatten_rules);
    RUN(reflect_used_only);
    RUN(reflect_tags);
    RUN(reflect_storage_buffer);
    RUN(reflect_storage_image_access);
    RUN(reflect_errors);
    RUN(reflect_location_limits);
    RUN(reflect_interface_block_names);
    RUN(reflect_merge_as_shdc);
    RUN(reflect_program_order);
    RUN(reflect_reserved_names);
    RUN(reflect_error_line);
    RUN(reflect_interface_error_loc);
}

// unity build: macros are local to this file
#undef REFLECT
#undef REFLECT_ERR
