// LLM maintained
// YAML reflection writer tests, see doc/spec/08-output-formats.md.
#include "test.h"
#include "pipe.h"
#include "out/yaml.h"


#define YAML_OUT SKCC_TEST_DIR "/../.fibs/skcc-yaml-test"

static const char* yaml_src =
    "@module tc\n"
    "@const int num 3\n"
    "@vs vs\n"
    "layout(binding=0) uniform vs_params { mat4 mvp; };\n"
    "in vec4 pos;\nout vec2 uv;\n"
    "void main() { gl_Position = mvp * pos; uv = pos.xy; }\n"
    "@end\n"
    "@fs fs\n"
    "layout(binding=0) uniform texture2D tex;\nlayout(binding=0) uniform sampler smp;\n"
    "in vec2 uv;\nout vec4 frag_color;\n"
    "void main() { frag_color = texture(sampler2D(tex, smp), uv); }\n"
    "@end\n"
    "@program texcube vs fs\n";

#define T_YAML_HAS(s, text) T_ASSERT(pipe_has(s, text))

TEST(yaml_keys) {
    const uint32_t slangs = _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL430) | _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL5) | _SKCC_SLANG_BIT(_SKCC_SLANG_METAL_MACOS);
    T_EQ_CSTR(pipe_run(&tp, yaml_src, slangs, PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&tp, slangs, "x");
    d.reflection = true;
    _skcc_str_t y = out_yaml(t_arena(), &d);
    T_ASSERT(_skcc_str_starts_with(y, _SKCC_STR("shaders:\n  -\n    slang: glsl430\n    programs:\n      -\n        name: texcube\n")));
    T_YAML_HAS(y, "        vertex_func:\n          path: x_tc_texcube_glsl430_vertex.glsl\n          is_binary: false\n          entry_point: main\n");
    T_YAML_HAS(y, "          entry_point: main0\n");
    T_YAML_HAS(y, "          d3d11_target: ps_5_0\n");
    T_YAML_HAS(y, "            slot: 0\n            type: vec4\n            base_type: Float\n            name: pos\n            glsl_name: pos\n");
    T_YAML_HAS(y, "            hlsl_sem_name: TEXCOORD\n            hlsl_sem_index: 0\n");
    // flattened uniform block, member list with --reflection
    T_YAML_HAS(y, "            glsl_uniforms:\n              -\n                type: vec4\n                array_count: 4\n"
        "                offset: 0\n                glsl_name: vs_params\n");
    T_YAML_HAS(y, "            members:\n              -\n                name: mvp\n                type: mat4\n");
    T_YAML_HAS(y, "            hlsl_register_b_n: 0\n");
    T_YAML_HAS(y, "            texture:\n              slot: 0\n              stage: fragment\n              name: tex\n"
        "              multisampled: false\n              type: 2d\n              sample_type: float\n");
    T_YAML_HAS(y, "            sampler_type: filtering\n            msl_sampler_n: 0\n");
    T_YAML_HAS(y, "            view_name: tex\n            sampler_name: smp\n            view_slot: 0\n            sampler_slot: 0\n"
        "            glsl_name: tex_smp\n");
    T_YAML_HAS(y, "consts:\n  -\n    name: num\n    type: int\n    value: 3\n");
}

// --x-stop-after reflect: no sources and no stage reflection
TEST(yaml_no_sources) {
    T_EQ_CSTR(pipe_run(&tp, yaml_src, _SKCC_SLANG_BIT(_SKCC_SLANG_SPIRV_VK), PIPE_REFLECT), "");
    out_desc_t d = pipe_out_desc(&tp, _SKCC_SLANG_BIT(_SKCC_SLANG_SPIRV_VK), "out");
    d.sources = 0;
    d.stages = 0;
    d.num_snippets = 0;
    _skcc_str_t y = out_yaml(t_arena(), &d);
    T_YAML_HAS(y, "          path: out_tc_texcube_spirv_vk_vertex\n          is_binary: true\n");
}

TEST(yaml_files) {
    T_EQ_CSTR(pipe_run(&tp, yaml_src, _SKCC_SLANG_BIT(_SKCC_SLANG_SPIRV_VK), PIPE_BACKEND), "");
    out_desc_t d = pipe_out_desc(&tp, _SKCC_SLANG_BIT(_SKCC_SLANG_SPIRV_VK), YAML_OUT);
    T_ASSERT(out_bare_yaml(t_arena(), &tp.diag, &d));
    _skcc_input_read_t f = fs_read_file(t_arena(), _SKCC_STR(YAML_OUT "_tc_reflection.yaml"));
    T_ASSERT(f.ok);
    _skcc_str_t text = f.text;
    T_YAML_HAS(text, "_tc_texcube_spirv_vk_fragment\n          is_binary: true\n");
    T_YAML_HAS(text, "spirv_set0_binding_n: 0\n");
    T_ASSERT(!pipe_has(text, "members:"));
    f = fs_read_file(t_arena(), _SKCC_STR(YAML_OUT "_tc_texcube_spirv_vk_vertex"));
    T_ASSERT(f.ok);
    text = f.text;
    T_ASSERT((text.len > 4) && ((uint8_t)text.ptr[0] == 0x03) && ((uint8_t)text.ptr[3] == 0x07));
}

void suite_out_yaml(void) {
    RUN(yaml_keys);
    RUN(yaml_no_sources);
    RUN(yaml_files);
}

// unity build: macros are local to this file
#undef YAML_OUT
#undef T_YAML_HAS
