// LLM maintained
// spirv_vk backend tests, see .claude/spec/07-backends.md.
#include "test.h"
#include "pipe.h"

static pipe_t p;

#define V SLANG_SPIRV_VK

static str_t gen(const char* src) {
    return pipe_run(&p, src, SLANG_BIT(V), PIPE_BACKEND);
}

// literal of "OpDecorate id deco <lit>" in a binary, -1 when not found
static int bin_deco(str_t bin, uint32_t id, uint32_t deco) {
    const uint32_t* w = (const uint32_t*)bin.ptr;
    int n = bin.len / 4;
    for (int i = 5; i < n;) {
        uint32_t len = w[i] >> 16;
        if (len == 0) {
            return -1;
        }
        if (((w[i] & 0xFFFF) == SPV_OP_DECORATE) && (len == 4) && (w[i + 1] == id) && (w[i + 2] == deco)) {
            return (int)w[i + 3];
        }
        i += (int)len;
    }
    return -1;
}

// literal of a decoration in a module, -1 when not found
static int mod_deco(const spv_module_t* m, uint32_t id, uint32_t deco) {
    for (const spv_inst_t* i = m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_DECORATE) && (i->num_ops == 3) && (i->ops[0] == id) && (i->ops[1] == deco)) {
            return (int)i->ops[2];
        }
    }
    return -1;
}

// reflection of a snippet in the SPIR-V family
static const refl_stage_t* stage(const char* snippet) {
    for (int i = 0; i < p.num_snippets; i++) {
        if (str_eq_cstr(p.input.snippets.items[i].name, snippet)) {
            return p.src_stages[(int)V * p.num_snippets + i];
        }
    }
    return 0;
}

#define T_SET_BINDING(bin, var, set, binding) do { \
    T_EQ_INT(bin_deco(bin, var, SPV_DECO_DESCRIPTOR_SET), set); \
    T_EQ_INT(bin_deco(bin, var, SPV_DECO_BINDING), binding); \
} while (0)

TEST(spirv_vk_texcube) {
    T_EQ_CSTR(gen(
        "@vs vs\n"
        "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
        "in vec4 pos;\nin vec2 texcoord0;\nout vec2 uv;\n"
        "void main() { gl_Position = mvp * pos; uv = texcoord0; }\n"
        "@end\n"
        "@fs fs\n"
        "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
        "in vec2 uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = texture(sampler2D(tex, smp), uv); }\n"
        "@end\n"
        "@program p vs fs\n"), "");
    str_t vs = pipe_source(&p, V, "vs");
    str_t fs = pipe_source(&p, V, "fs");
    T_ASSERT((vs.len > 20) && ((vs.len % 4) == 0));
    T_EQ_INT(((const uint32_t*)vs.ptr)[0], SPV_MAGIC);
    const refl_stage_t* rv = stage("vs");
    const refl_stage_t* rf = stage("fs");
    T_ASSERT(rv && rf);
    T_SET_BINDING(vs, rv->bindings.ubs.items[0].var, 0, 0);
    T_SET_BINDING(fs, rf->bindings.textures.items[0].var, 1, 0);
    T_SET_BINDING(fs, rf->bindings.samplers.items[0].var, 1, 32);
    T_ASSERT(pipe_src_valid(&p));
}

TEST(spirv_vk_bindings) {
    // bindings come from the slots, the shared module stays unchanged
    T_EQ_CSTR(gen(
        "@vs vs\nvoid main() { gl_Position = vec4(0.0); }\n@end\n"
        "@fs fs\n"
        "layout(binding=2) uniform fs_params { vec4 tint; };\n"
        "layout(binding=4) uniform texture2D tex;\nlayout(binding=5) uniform sampler smp;\n"
        "struct item_t { vec4 v; };\nlayout(binding=3) readonly buffer sb { item_t items[]; };\n"
        "out vec4 c;\n"
        "void main() { c = texture(sampler2D(tex, smp), vec2(0.5)) * tint + items[1].v; }\n"
        "@end\n"
        "@cs cs\nlayout(local_size_x=32) in;\n"
        "layout(binding=1, rgba8) uniform writeonly image2D img;\n"
        "void main() { imageStore(img, ivec2(gl_GlobalInvocationID.xy), vec4(1.0)); }\n"
        "@end\n"
        "@program p vs fs\n@program c cs\n"), "");
    str_t fs = pipe_source(&p, V, "fs");
    str_t cs = pipe_source(&p, V, "cs");
    const refl_stage_t* rf = stage("fs");
    const refl_stage_t* rc = stage("cs");
    T_ASSERT(rf && rc);
    T_SET_BINDING(fs, rf->bindings.ubs.items[0].var, 0, 2);
    T_SET_BINDING(fs, rf->bindings.textures.items[0].var, 1, 4);
    T_SET_BINDING(fs, rf->bindings.samplers.items[0].var, 1, 37);
    T_SET_BINDING(fs, rf->bindings.sbufs.items[0].var, 1, 3);
    T_SET_BINDING(cs, rc->bindings.simgs.items[0].var, 1, 1);
    // the stage module keeps the GLSL binding of the sampler
    const spv_module_t* m = pipe_module(&p, "fs");
    T_ASSERT(m);
    T_EQ_INT(mod_deco(m, rf->bindings.samplers.items[0].var, SPV_DECO_BINDING), 5);
    T_ASSERT(pipe_src_valid(&p));
}

void suite_back_spirv_vk(void) {
    RUN(spirv_vk_texcube);
    RUN(spirv_vk_bindings);
}
