// LLM maintained
// Lowering tests: one test per rule area of doc/spec/04-spirv-ir.md.
// Each module is also checked with spirv-val when .tools/bin/spirv-val
// exists (see tests/build_tools.sh).
#include "test.h"
#include <stdlib.h>

#define VAL_TOOL SKCC_TEST_DIR "/../.tools/bin/spirv-val"
#define VAL_FILE SKCC_TEST_DIR "/../.fibs/skcc-lower-test.spv"

static _skcc_sema_t lower_sema;
static _skcc_spv_module_t lower_mod;

static _skcc_str_t lower_first_error(void) {
    for (int i = 0; i < diag.msgs.len; i++) {
        if (diag.msgs.items[i].kind == _SKCC_DIAG_ERROR) {
            return diag.msgs.items[i].msg;
        }
    }
    return _SKCC_STR("");
}

// true when spirv-val accepts the module (or is not built)
static bool validate(void) {
    FILE* f = fopen(VAL_TOOL, "rb");
    if (!f) {
        return true;
    }
    fclose(f);
    _skcc_spv_words_t w = { 0 };
    _skcc_spv_write(&lower_mod, t_arena(), &w);
    if (!fs_write_file(_SKCC_STR(VAL_FILE), w.items, sizeof(uint32_t) * (size_t)w.len)) {
        return false;
    }
    if (system("'" VAL_TOOL "' --target-env vulkan1.0 '" VAL_FILE "'") != 0) {
        _skcc_strbuf_t sb;
        _skcc_sb_init(&sb, t_arena());
        _skcc_spv_dump(&lower_mod, &sb);
        fprintf(stderr, "%.*s", _SKCC_STR_ARG(_skcc_sb_str(&sb)));
        return false;
    }
    return true;
}

// front end + lower, returns the first error or ""
static _skcc_str_t lower(_skcc_stage_t stage, const char* src) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t toks = { 0 };
    _skcc_lex_run(t_arena(), &diag, _skcc_str_from_cstr(src), 0, 0, &raw);
    _skcc_pp_run(t_arena(), &diag, &raw, &toks);
    _skcc_lex_classify_keywords(&toks);
    _skcc_ast_node_t* root = _skcc_parse_run(t_arena(), &diag, &toks);
    if (diag.num_errors == 0) {
        _skcc_sema_run(&lower_sema, t_arena(), &diag, root, stage);
    }
    if (diag.num_errors == 0) {
        _skcc_lower_run(&lower_sema, t_arena(), &diag, &lower_mod);
    }
    if ((diag.num_errors == 0) && !validate()) {
        return _SKCC_STR("spirv-val failed");
    }
    return lower_first_error();
}

#define LOWER(stage, src) T_EQ_CSTR(lower(stage, src), "")

// number of instructions with an opcode (module sections and functions)
static int count_op(uint16_t op) {
    int n = 0;
    for (int s = 0; s < _SKCC_SPV_SEC_NUM; s++) {
        for (const _skcc_spv_inst_t* i = lower_mod.sections[s].first; i; i = i->next) {
            n += (i->op == op) ? 1 : 0;
        }
    }
    for (const _skcc_spv_func_t* f = lower_mod.first_func; f; f = f->next) {
        n += (f->def->op == op) ? 1 : 0;
        for (const _skcc_spv_inst_t* i = f->params.first; i; i = i->next) {
            n += (i->op == op) ? 1 : 0;
        }
        for (const _skcc_spv_block_t* b = f->first; b; b = b->next) {
            n += (op == _SKCC_SPV_OP_LABEL) ? 1 : 0;
            for (const _skcc_spv_inst_t* i = b->insts.first; i; i = i->next) {
                n += (i->op == op) ? 1 : 0;
            }
        }
    }
    return n;
}

// id with an OpName, 0 when there is none
static uint32_t named(const char* name) {
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_NAME) && _skcc_str_eq_cstr(_skcc_spv_get_str(t_arena(), i->ops, i->num_ops, 1), name)) {
            return i->ops[0];
        }
    }
    return 0;
}

// first literal of a decoration on an id, -1 when not decorated, -2 for no literal
static int deco(uint32_t id, _skcc_spv_decoration_t d) {
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_DECORATE) && (i->ops[0] == id) && (i->ops[1] == (uint32_t)d)) {
            return (i->num_ops > 2) ? (int)i->ops[2] : -2;
        }
    }
    return -1;
}

static bool has_mode(_skcc_spv_exec_mode_t mode) {
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_EXECUTION_MODE].first; i; i = i->next) {
        if (i->ops[1] == (uint32_t)mode) {
            return true;
        }
    }
    return false;
}

static const _skcc_spv_inst_t* def_of(uint32_t id) {
    return _skcc_spv_def(&lower_mod, id);
}

TEST(lower_entry_point) {
    LOWER(_SKCC_STAGE_FS, "layout(location=0) out vec4 c;\nvoid main() { c = vec4(1.0); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_ENTRY_POINT), 1);
    T_EQ_INT(lower_mod.sections[_SKCC_SPV_SEC_ENTRY_POINT].first->ops[0], _SKCC_SPV_MODEL_FRAGMENT);
    T_ASSERT(has_mode(_SKCC_SPV_MODE_ORIGIN_UPPER_LEFT));
    T_ASSERT(!has_mode(_SKCC_SPV_MODE_DEPTH_REPLACING));
    T_EQ_INT(lower_mod.version, _SKCC_SPV_VERSION_1_0);
    LOWER(_SKCC_STAGE_FS, "void main() { gl_FragDepth = 0.5; }\n");
    T_ASSERT(has_mode(_SKCC_SPV_MODE_DEPTH_REPLACING));
    LOWER(_SKCC_STAGE_FS, "layout(early_fragment_tests) in;\nlayout(depth_less) out float gl_FragDepth;\nvoid main() { gl_FragDepth = 0.5; }\n");
    T_ASSERT(has_mode(_SKCC_SPV_MODE_EARLY_FRAGMENT_TESTS));
    T_ASSERT(has_mode(_SKCC_SPV_MODE_DEPTH_LESS));
    LOWER(_SKCC_STAGE_CS, "layout(local_size_x=8, local_size_y=2) in;\nvoid main() { }\n");
    const _skcc_spv_inst_t* m = lower_mod.sections[_SKCC_SPV_SEC_EXECUTION_MODE].first;
    T_ASSERT(m && (m->ops[1] == _SKCC_SPV_MODE_LOCAL_SIZE));
    T_ASSERT((m->ops[2] == 8) && (m->ops[3] == 2) && (m->ops[4] == 1));
}

TEST(lower_workgroup_size_spec) {
    LOWER(_SKCC_STAGE_CS,
        "layout(local_size_x_id=3, local_size_y=4) in;\n"
        "layout(binding=0) buffer B { uvec3 v; };\n"
        "void main() { v = gl_WorkGroupSize; }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_SPEC_CONSTANT_COMPOSITE), 1);
    uint32_t wg = 0;
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_GLOBALS].first; i; i = i->next) {
        if (i->op == _SKCC_SPV_OP_SPEC_CONSTANT_COMPOSITE) {
            wg = i->id;
        }
    }
    T_EQ_INT(deco(wg, _SKCC_SPV_DECO_BUILT_IN), _SKCC_SPV_BUILTIN_WORKGROUP_SIZE);
    T_EQ_INT(deco(def_of(wg)->ops[0], _SKCC_SPV_DECO_SPEC_ID), 3);
}

TEST(lower_locations) {
    LOWER(_SKCC_STAGE_VS,
        "in vec4 a;\nlayout(location=0) in vec4 b;\nin mat2 m;\nin vec2 c;\n"
        "out vec4 o0;\nlayout(location=1) out vec4 o1;\nout vec4 o2;\n"
        "void main() { o0 = a + b; o1 = vec4(m[0], c); o2 = a; gl_Position = b; }\n");
    T_EQ_INT(deco(named("b"), _SKCC_SPV_DECO_LOCATION), 0);
    T_EQ_INT(deco(named("a"), _SKCC_SPV_DECO_LOCATION), 1);
    T_EQ_INT(deco(named("m"), _SKCC_SPV_DECO_LOCATION), 2);
    T_EQ_INT(deco(named("c"), _SKCC_SPV_DECO_LOCATION), 4);
    T_EQ_INT(deco(named("o0"), _SKCC_SPV_DECO_LOCATION), 0);
    T_EQ_INT(deco(named("o1"), _SKCC_SPV_DECO_LOCATION), 1);
    T_EQ_INT(deco(named("o2"), _SKCC_SPV_DECO_LOCATION), 2);
    T_EQ_INT(deco(named("gl_Position"), _SKCC_SPV_DECO_BUILT_IN), _SKCC_SPV_BUILTIN_POSITION);
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) in vec4 a;\n"
        "layout(location=1) flat in ivec2 i;\n"
        "layout(location=1, component=2) in vec2 x;\n"
        "layout(location=0) out vec4 c;\n"
        "void main() { c = a + vec4(i, x); }\n");
    T_EQ_INT(deco(named("i"), _SKCC_SPV_DECO_FLAT), -2);
    T_EQ_INT(deco(named("x"), _SKCC_SPV_DECO_COMPONENT), 2);
    T_EQ_INT(deco(named("a"), _SKCC_SPV_DECO_FLAT), -1);
    // no free range of automatic locations
    T_EQ_CSTR(lower(_SKCC_STAGE_VS,
        "layout(location=1) in vec4 a[255];\nin vec4 b[2];\n"
        "void main() { gl_Position = a[0] + b[1]; }\n"),
        "no free location for 'b'");
}

TEST(lower_resources) {
    LOWER(_SKCC_STAGE_FS,
        "layout(binding=2) uniform params { vec4 v; };\n"
        "layout(binding=3) uniform texture2D t;\n"
        "layout(binding=1) uniform sampler s;\n"
        "layout(binding=0) readonly buffer sb { vec4 data[]; };\n"
        "layout(location=0) out vec4 c;\n"
        "void main() { c = v + texture(sampler2D(t, s), v.xy) + data[0]; }\n");
    T_EQ_INT(deco(named("params"), _SKCC_SPV_DECO_BLOCK), -2);
    T_EQ_INT(deco(named("sb"), _SKCC_SPV_DECO_BUFFER_BLOCK), -2);
    uint32_t ub = 0;
    uint32_t bb = 0;
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_GLOBALS].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_VARIABLE) && (i->ops[0] == _SKCC_SPV_SC_UNIFORM)) {
            uint32_t pointee = def_of(i->type)->ops[1];
            if (pointee == named("params")) {
                ub = i->id;
            } else if (pointee == named("sb")) {
                bb = i->id;
            }
        }
    }
    T_ASSERT(ub && bb);
    T_EQ_INT(deco(ub, _SKCC_SPV_DECO_DESCRIPTOR_SET), 0);
    T_EQ_INT(deco(ub, _SKCC_SPV_DECO_BINDING), 2);
    T_EQ_INT(deco(bb, _SKCC_SPV_DECO_DESCRIPTOR_SET), 1);
    T_EQ_INT(deco(bb, _SKCC_SPV_DECO_BINDING), 0);
    T_EQ_INT(deco(named("t"), _SKCC_SPV_DECO_DESCRIPTOR_SET), 1);
    T_EQ_INT(deco(named("t"), _SKCC_SPV_DECO_BINDING), 3);
    T_EQ_INT(deco(named("s"), _SKCC_SPV_DECO_DESCRIPTOR_SET), 1);
    // separate textures: depth 0
    const _skcc_spv_inst_t* img = def_of(def_of(def_of(named("t"))->type)->ops[1]);
    T_EQ_INT(img->op, _SKCC_SPV_OP_TYPE_IMAGE);
    T_EQ_INT(img->ops[2], 0);
    // set and binding default
    LOWER(_SKCC_STAGE_FS, "uniform sampler2D tex;\nlayout(location=0) out vec4 c;\nvoid main() { c = texture(tex, vec2(0.5)); }\n");
    T_EQ_INT(deco(named("tex"), _SKCC_SPV_DECO_DESCRIPTOR_SET), 1);
    T_EQ_INT(deco(named("tex"), _SKCC_SPV_DECO_BINDING), 0);
}

TEST(lower_block_layout) {
    LOWER(_SKCC_STAGE_VS,
        "struct s_t { vec3 a; float b[2]; };\n"
        "layout(binding=0, std140) uniform U { bool on; vec3 v; s_t s; layout(row_major) mat2x3 m; } u;\n"
        "layout(binding=1, std430) buffer B { float f[3]; s_t s; } b;\n"
        "void main() { b.f[0] = u.on ? u.v.x : u.s.b[1]; b.s = u.s; gl_Position = vec4(u.m[0], 1.0); }\n");
    // bool is stored as uint and converted on load
    const _skcc_spv_inst_t* u = def_of(named("U"));
    T_EQ_INT(u->op, _SKCC_SPV_OP_TYPE_STRUCT);
    const _skcc_spv_inst_t* on = def_of(u->ops[0]);
    T_EQ_INT(on->op, _SKCC_SPV_OP_TYPE_INT);
    T_ASSERT(count_op(_SKCC_SPV_OP_I_NOT_EQUAL) >= 1);
    // std140, std430 and plain (value) copies of s_t are distinct types
    int structs = 0;
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_DEBUG].first; i; i = i->next) {
        structs += ((i->op == _SKCC_SPV_OP_NAME) && _skcc_str_eq_cstr(_skcc_spv_get_str(t_arena(), i->ops, i->num_ops, 1), "s_t")) ? 1 : 0;
    }
    T_EQ_INT(structs, 3);
    int strides = 0;
    int row_major = 0;
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_DECORATE) && (i->ops[1] == _SKCC_SPV_DECO_ARRAY_STRIDE)) {
            strides |= (i->ops[2] == 16) ? 1 : (i->ops[2] == 4) ? 2 : 0;
        }
        if ((i->op == _SKCC_SPV_OP_MEMBER_DECORATE) && (i->ops[2] == _SKCC_SPV_DECO_ROW_MAJOR)) {
            row_major++;
        }
    }
    T_EQ_INT(strides, 3);
    T_EQ_INT(row_major, 1);
}

TEST(lower_buffer_default_std430) {
    // buffer blocks without a layout qualifier are std430: struct stride 20, not 32
    LOWER(_SKCC_STAGE_VS,
        "struct args_t { uint a; uint b; uint c; int d; uint e; };\n"
        "layout(binding=0) readonly buffer B { args_t args[]; };\n"
        "void main() { gl_Position = vec4(float(args[1].e)); }\n");
    int stride = 0;
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_DECORATE) && (i->ops[1] == _SKCC_SPV_DECO_ARRAY_STRIDE)) {
            stride = (int)i->ops[2];
        }
    }
    T_EQ_INT(stride, 20);
}

TEST(lower_functions) {
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) out vec4 c;\n"
        "void unused() { }\n"
        "float f(float x, out float y, inout float z) { y = x; z += x; return x * 2.0; }\n"
        "float g(float x) { if (x > 0.0) { return 1.0; } }\n"
        "void main() { float y; float z = 1.0; c = vec4(f(0.5, y, z), y, z, g(z)); }\n");
    T_EQ_INT(named("unused"), 0);
    T_ASSERT(named("f") && named("g"));
    // main is the first function
    T_EQ_INT(lower_mod.first_func->def->id, named("main"));
    // all parameters are function pointers
    int params = 0;
    for (const _skcc_spv_func_t* fn = lower_mod.first_func; fn; fn = fn->next) {
        for (const _skcc_spv_inst_t* p = fn->params.first; p; p = p->next) {
            const _skcc_spv_inst_t* t = def_of(p->type);
            T_ASSERT((t->op == _SKCC_SPV_OP_TYPE_POINTER) && (t->ops[0] == _SKCC_SPV_SC_FUNCTION));
            params++;
        }
    }
    T_EQ_INT(params, 4);
    // falling off a non-void function returns a null value
    T_ASSERT(count_op(_SKCC_SPV_OP_CONSTANT_NULL) >= 1);
}

TEST(lower_opaque_params) {
    LOWER(_SKCC_STAGE_FS,
        "layout(binding=0) uniform texture2D t;\n"
        "layout(binding=0) uniform sampler s;\n"
        "layout(location=0) out vec4 c;\n"
        "vec4 get(texture2D tt, sampler ss) { return texture(sampler2D(tt, ss), vec2(0.5)); }\n"
        "void main() { c = get(t, s); }\n");
    const _skcc_spv_inst_t* p = lower_mod.first_func->next->params.first;
    T_EQ_INT(def_of(p->type)->ops[0], _SKCC_SPV_SC_UNIFORM_CONSTANT);
    T_EQ_CSTR(lower(_SKCC_STAGE_FS,
        "layout(binding=0) uniform texture2D t;\n"
        "layout(binding=0) uniform sampler s;\n"
        "vec4 get(sampler2D ts) { return texture(ts, vec2(0.5)); }\n"
        "void main() { get(sampler2D(t, s)); }\n"),
        "sampler constructor must appear at point of use");
    T_EQ_CSTR(lower(_SKCC_STAGE_CS,
        "layout(binding=0, rgba8) uniform writeonly image2D img;\n"
        "void put(writeonly image2D i) { imageStore(i, ivec2(0), vec4(1.0)); }\n"
        "void main() { put(img); }\n"),
        "image with a format qualifier can't be a function argument");
    T_EQ_CSTR(lower(_SKCC_STAGE_CS,
        "layout(binding=0, rgba8) uniform readonly image2D imgs[2];\n"
        "void get(readonly image2D i[2]) { imageLoad(i[0], ivec2(0)); }\n"
        "void main() { get(imgs); }\n"),
        "image with a format qualifier can't be a function argument");
    LOWER(_SKCC_STAGE_CS,
        "layout(binding=0) uniform writeonly image2D imgs[2];\n"
        "void put(writeonly image2D i[2]) { imageStore(i[1], ivec2(0), vec4(1.0)); }\n"
        "void main() { put(imgs); }\n");
}

TEST(lower_short_circuit) {
    // trivial right operand (glslang isTrivial): OpLogicalAnd / OpLogicalOr, no branches
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) flat in ivec2 v;\nlayout(location=0) out vec4 c;\n"
        "void main() { int x = v.x; int y = v.y; c = vec4(float((x > 0) && (y > 0)), float((x > 1) || (y > 1)), 0.0, 1.0); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_AND), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_OR), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 0);
    // constant index, member, one component, bool() of a leaf; not trivial:
    // not and bool() of a member access (a uniform block member is one)
    LOWER(_SKCC_STAGE_FS,
        "struct s_t { bool b; };\n"
        "layout(binding=0) uniform params { int k; };\n"
        "layout(location=0) flat in ivec2 v;\nlayout(location=0) out vec4 c;\n"
        "void main() { bool a[2] = bool[2](true, false); s_t s = s_t(true); bvec2 bv = bvec2(v); int i = v.x;\n"
        "  c = vec4(float((i > 0) && a[1]), float((i > 1) && s.b), float((i > 2) && bv.y), float((i > 3) && !bv.x));\n"
        "  c.x += float((i > 4) && bool(k)) + float((i > 5) && bool(i)); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_AND), 4);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 2);
    // side effects on the right: a selection
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) flat in ivec2 v;\nlayout(location=0) out vec4 c;\n"
        "int n = 0;\nbool bump() { n++; return n > 2; }\n"
        "void main() { c = vec4(float((v.x > 0) && bump())); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_AND), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 1);
    // not trivial: buffer reads (constant index into a runtime array), integer
    // division, pipeline inputs, operations on operations
    LOWER(_SKCC_STAGE_CS,
        "layout(local_size_x=32) in;\n"
        "struct item { float v; int n; };\n"
        "layout(binding=0) buffer sb { item items[]; };\n"
        "void main() {\n"
        "    int d = items[0].n;\n"
        "    if (int(items.length()) > 5 && items[5].v > 0.0) { items[0].v = 1.0; }\n"
        "    if (d != 0 && (100 / d) > 2) { items[1].v = 2.0; }\n"
        "}\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_AND), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 4);
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) flat in ivec2 v;\nlayout(location=0) out vec4 c;\n"
        "void main() { int x = v.x; c = vec4(float((x > 0) && (v.y > 0)), float((x > 1) || (x + 1 > 1)), 0.0, 1.0); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_AND), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOGICAL_OR), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 2);
}

TEST(lower_ternary) {
    // variables and constants: OpSelect
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) in vec4 v;\nlayout(location=0) out vec4 c;\n"
        "void main() { vec4 w = v.wzyx; float f = v.z; c = (v.x > 0.5) ? v : w; c.x = (v.y > 0.5) ? 1.0 : f; }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECT), 2);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 0);
    // other expressions: a selection (glslang)
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) in vec4 v;\nlayout(location=0) out vec4 c;\n"
        "void main() { c = (v.x > 0.5) ? v : v.wzyx; }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECT), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 1);
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) in vec4 v;\nlayout(location=0) out vec4 c;\n"
        "vec4 f(vec4 x) { return x * 2.0; }\n"
        "void main() { c = (v.x > 0.5) ? v : f(v); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECT), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SELECTION_MERGE), 1);
}

TEST(lower_control_flow) {
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) flat in int n;\nlayout(location=0) out vec4 c;\n"
        "void main() {\n"
        "  float s = 0.0;\n"
        "  for (int i = 0; i < n; i++) { if (i == 2) { continue; } if (s > 9.0) { break; } s += 1.0; }\n"
        "  while (s > 1.0) { s *= 0.5; }\n"
        "  do { s += 1.0; } while (s < 3.0);\n"
        "  switch (n) { case 0: s = 1.0; case 1: s += 1.0; break; default: s = 0.0; }\n"
        "  if (s < 0.0) { discard; }\n"
        "  c = vec4(s);\n"
        "  return;\n"
        "  c = vec4(0.0);\n"
        "}\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_LOOP_MERGE), 3);
    T_EQ_INT(count_op(_SKCC_SPV_OP_SWITCH), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_KILL), 1);
    T_EQ_INT(count_op(245), 0);    // OpPhi
    // dead code after return is dropped
    T_EQ_INT(count_op(_SKCC_SPV_OP_RETURN), 1);
}

TEST(lower_textures) {
    // implicit lod outside fragment shaders: explicit lod 0
    LOWER(_SKCC_STAGE_VS,
        "layout(binding=0) uniform sampler2D t;\nlayout(location=0) in vec4 p;\n"
        "void main() { gl_Position = texture(t, p.xy) + textureOffset(t, p.xy, ivec2(1)); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_SAMPLE_IMPLICIT_LOD), 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_SAMPLE_EXPLICIT_LOD), 2);
    LOWER(_SKCC_STAGE_FS,
        "layout(binding=0) uniform texture2D t;\nlayout(binding=0) uniform samplerShadow s;\n"
        "layout(location=0) in vec4 p;\nlayout(location=0) out vec4 c;\n"
        "void main() { c = vec4(texture(sampler2DShadow(t, s), p.xyz)) + texelFetch(sampler2D(t, s), ivec2(p.xy), 0)"
        " + textureGather(sampler2D(t, s), p.xy, 1) + vec4(textureSize(sampler2D(t, s), 0), 0.0, 0.0); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_SAMPLE_DREF_IMPLICIT_LOD), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_FETCH), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_GATHER), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_QUERY_SIZE_LOD), 1);
    T_ASSERT(count_op(_SKCC_SPV_OP_IMAGE) >= 2);
}

TEST(lower_images) {
    LOWER(_SKCC_STAGE_CS,
        "layout(local_size_x=1) in;\n"
        "layout(binding=0, r32ui) uniform uimage2D img;\n"
        "layout(binding=1, rgba8) uniform readonly image2D src;\n"
        "void main() { uint v = imageAtomicAdd(img, ivec2(0), 1u); imageStore(img, ivec2(1), uvec4(v + uint(imageLoad(src, ivec2(0)).x))); }\n");
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_TEXEL_POINTER), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_ATOMIC_I_ADD), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_READ), 1);
    T_EQ_INT(count_op(_SKCC_SPV_OP_IMAGE_WRITE), 1);
    T_EQ_INT(deco(named("src"), _SKCC_SPV_DECO_NON_WRITABLE), -2);
    const _skcc_spv_inst_t* img = def_of(def_of(def_of(named("img"))->type)->ops[1]);
    T_EQ_INT(img->ops[5], 2);
    T_EQ_INT(img->ops[6], 33);      // R32ui
}

TEST(lower_spec_constants) {
    LOWER(_SKCC_STAGE_FS,
        "layout(constant_id=1) const int k = 3;\n"
        "layout(constant_id=2) const bool b = true;\n"
        "layout(location=0) out vec4 c;\n"
        "void main() { c = vec4(float(k + 1), float(b), 0.0, 1.0); }\n");
    T_EQ_INT(deco(named("k"), _SKCC_SPV_DECO_SPEC_ID), 1);
    T_EQ_INT(deco(named("b"), _SKCC_SPV_DECO_SPEC_ID), 2);
    T_EQ_INT(def_of(named("k"))->op, _SKCC_SPV_OP_SPEC_CONSTANT);
    T_EQ_INT(def_of(named("b"))->op, _SKCC_SPV_OP_SPEC_CONSTANT_TRUE);
}

TEST(lower_globals) {
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) in vec4 v;\nlayout(location=0) out vec4 c;\n"
        "float g = v.x * 2.0;\nconst float k[2] = float[](1.0, 2.0);\n"
        "void main() { c = vec4(g + k[int(v.y)]); }\n");
    T_EQ_INT(def_of(named("g"))->ops[0], _SKCC_SPV_SC_PRIVATE);
    // the initializer runs in main
    const _skcc_spv_inst_t* st = 0;
    for (const _skcc_spv_inst_t* i = lower_mod.first_func->first->insts.first; i; i = i->next) {
        if ((i->op == _SKCC_SPV_OP_STORE) && (i->ops[0] == named("g"))) {
            st = i;
        }
    }
    T_ASSERT(st != 0);
    // a function called only by a global initializer is lowered
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) out vec4 c;\n"
        "float helper() { return 2.0; }\nfloat g = helper();\n"
        "void main() { c = vec4(g); }\n");
    T_ASSERT(named("helper") != 0);
    T_EQ_INT(count_op(_SKCC_SPV_OP_FUNCTION_CALL), 1);
}

TEST(lower_lvalues) {
    // a scalar with a one-component swizzle is the scalar itself
    LOWER(_SKCC_STAGE_FS,
        "layout(location=0) out vec4 c;\n"
        "void set(out float x) { x = 3.0; }\n"
        "void main() { float f; f.x = 2.0; set(f.x); vec4 v; v.x.x = f; v.yzw = vec3(f.xx, f); c = v; }\n");
    T_EQ_CSTR(lower(_SKCC_STAGE_FS, "void main() { float f; f.xx = vec2(1.0); }\n"), "assignment: swizzle with repeated components is not an l-value");
    // a write through a dynamic index into a swizzle is not supported (glslang accepts it)
    static const char* swz_dyn[] = {
        "v.zw[i] = 1.0;",
        "v.zw[i]++;",
        "v.zw[i] += 1.0;",
        "set(v.zw[i]);",
    };
    for (int k = 0; k < _SKCC_COUNTOF(swz_dyn); k++) {
        _skcc_str_t src = _skcc_str_fmt(t_arena(), "layout(location=0) out vec4 c;\nlayout(location=0) flat in int i;\nvoid set(out float x) { x = 3.0; }\nvoid main() { vec4 v = vec4(0.0); %s c = v; }\n", swz_dyn[k]);
        T_EQ_CSTR(lower(_SKCC_STAGE_FS, src.ptr), "this assignment target is not supported");
    }
    // a constant index is supported
    LOWER(_SKCC_STAGE_FS, "layout(location=0) out vec4 c;\nvoid main() { vec4 v = vec4(0.0); v.zw[1] = 1.0; v.zw[0]++; c = v; }\n");
}

TEST(lower_capabilities) {
    LOWER(_SKCC_STAGE_VS,
        "out float gl_ClipDistance[1];\nlayout(location=0) in dvec2 d;\n"
        "void main() { gl_ClipDistance[0] = float(d.x); gl_Position = vec4(0.0); }\n");
    bool clip = false;
    bool f64 = false;
    for (const _skcc_spv_inst_t* i = lower_mod.sections[_SKCC_SPV_SEC_CAPABILITY].first; i; i = i->next) {
        clip |= (i->ops[0] == _SKCC_SPV_CAP_CLIP_DISTANCE);
        f64 |= (i->ops[0] == _SKCC_SPV_CAP_FLOAT64);
    }
    T_ASSERT(clip && f64);
}

// "const float tbl[n] = float[](1.0, ...)" in a fragment shader
static const char* lower_big_array(int n) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_printf(&sb, "layout(location=0) out vec4 c;\nlayout(binding=0) uniform P { int k; };\nconst float tbl[%d] = float[](", n);
    for (int i = 0; i < n; i++) {
        _skcc_sb_printf(&sb, "%s1.0", (i > 0) ? "," : "");
    }
    _skcc_sb_printf(&sb, "%s", ");\nvoid main() { c = vec4(tbl[k]); }\n");
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

TEST(lower_instruction_size) {
    // SPIR-V instructions have at most 65535 words
    LOWER(_SKCC_STAGE_FS, lower_big_array(65532));
    T_EQ_CSTR(lower(_SKCC_STAGE_FS, lower_big_array(65533)), "an array or struct value has too many elements (SPIR-V limit: 65532)");
    T_EQ_INT(diag.num_errors, 1);
}

// front end only (the call graph for lower_collect_funcs()), returns the first error or ""
static _skcc_str_t lower_front(_skcc_stage_t stage, const char* src) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t toks = { 0 };
    _skcc_lex_run(t_arena(), &diag, _skcc_str_from_cstr(src), 0, 0, &raw);
    _skcc_pp_run(t_arena(), &diag, &raw, &toks);
    _skcc_lex_classify_keywords(&toks);
    _skcc_ast_node_t* root = _skcc_parse_run(t_arena(), &diag, &toks);
    if (diag.num_errors == 0) {
        _skcc_sema_run(&lower_sema, t_arena(), &diag, root, stage);
    }
    return lower_first_error();
}

// the recursive pre-order walk that _skcc_lower_collect_funcs() replaces
static void ref_collect(const _skcc_sym_t* f, bool* seen, _skcc_strbuf_t* sb) {
    if (seen[f->fn.index]) {
        return;
    }
    seen[f->fn.index] = true;
    _skcc_sb_printf(sb, "%s%.*s", (sb->len > 0) ? " " : "", _SKCC_STR_ARG(f->name));
    for (int i = 0; i < f->fn.calls.len; i++) {
        ref_collect(f->fn.calls.items[i], seen, sb);
    }
}

// names of the functions that lower_collect_funcs() gives for main;
// "MISMATCH" when the recursive walk gives another order
static _skcc_str_t collect_order(void) {
    _skcc_sym_list_t l = _skcc_lower_collect_funcs(t_arena(), &lower_sema, lower_sema.main);
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (int i = 0; i < l.len; i++) {
        _skcc_sb_printf(&sb, "%s%.*s", i ? " " : "", _SKCC_STR_ARG(l.items[i]->name));
    }
    _skcc_strbuf_t ref;
    _skcc_sb_init(&ref, t_arena());
    bool* seen = _SKCC_ARENA_NEW_N(t_arena(), bool, lower_sema.funcs.len);
    ref_collect(lower_sema.main, seen, &ref);
    if (!_skcc_str_eq(_skcc_sb_str(&sb), _skcc_sb_str(&ref))) {
        return _SKCC_STR("MISMATCH");
    }
    return _skcc_sb_str(&sb);
}

// functions to lower: pre-order from main (depth first, calls in order,
// each function once), as the recursive walk
TEST(lower_collect_funcs) {
    // diamond
    T_EQ_CSTR(lower_front(_SKCC_STAGE_VS, "float d(float x) { return x; }\nfloat b(float x) { return d(x); }\nfloat c(float x) { return d(x) + 1.0; }\n"
                          "void main() { gl_Position = vec4(b(1.0) * c(2.0)); }"), "");
    T_EQ_CSTR(collect_order(), "main b d c");
    // shared callees, called more than once
    T_EQ_CSTR(lower_front(_SKCC_STAGE_VS, "float s(float x) { return sin(x); }\nfloat t(float x) { return s(x) + s(x * 2.0); }\n"
                          "float u(float x) { return t(x) + s(x); }\nfloat w(float x) { return u(x) * t(x); }\n"
                          "void main() { gl_Position = vec4(w(1.0), s(1.0), u(1.0), t(1.0)); }"), "");
    T_EQ_CSTR(collect_order(), "main w u t s");
    // prototypes before the definitions; unused functions are not lowered (module order)
    LOWER(_SKCC_STAGE_VS, "float p3(float x);\nfloat p1(float x);\nfloat p2(float x);\nfloat n(float x) { return p3(x); }\n"
                          "void main() { gl_Position = vec4(p2(1.0) + p1(1.0)); }\n"
                          "float p1(float x) { return p3(x) + 1.0; }\nfloat p2(float x) { return p3(x) * p1(x); }\nfloat p3(float x) { return x; }");
    T_EQ_CSTR(collect_order(), "main p2 p3 p1");
    T_EQ_INT(count_op(_SKCC_SPV_OP_FUNCTION), 4);
    // calls of global initializers come after the calls of main
    T_EQ_CSTR(lower_front(_SKCC_STAGE_VS, "float h(float x) { return x * 4.0; }\nfloat k() { return h(2.0); }\nfloat g = k();\n"
                          "void main() { gl_Position = vec4(g + h(1.0)); }"), "");
    T_EQ_CSTR(collect_order(), "main h k");
    // a long chain: no recursion per call level
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "float f0(float x) { return x * 1.5; }\n");
    for (int i = 1; i < 2000; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + 1.0; }\n", i, i - 1);
    }
    _skcc_sb_puts(&sb, "void main() { gl_Position = vec4(f1999(1.0)); }\n");
    T_EQ_CSTR(lower_front(_SKCC_STAGE_VS, _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb))), "");
    _skcc_sym_list_t l = _skcc_lower_collect_funcs(t_arena(), &lower_sema, lower_sema.main);
    T_EQ_INT(l.len, 2001);
    T_ASSERT(l.items[0] == lower_sema.main);
    T_EQ_CSTR(l.items[1]->name, "f1999");
    T_EQ_CSTR(l.items[2000]->name, "f0");
    T_ASSERT(!_skcc_str_eq_cstr(collect_order(), "MISMATCH"));
}

void suite_spirv_lower(void) {
    RUN(lower_entry_point);
    RUN(lower_workgroup_size_spec);
    RUN(lower_locations);
    RUN(lower_resources);
    RUN(lower_block_layout);
    RUN(lower_buffer_default_std430);
    RUN(lower_functions);
    RUN(lower_opaque_params);
    RUN(lower_short_circuit);
    RUN(lower_ternary);
    RUN(lower_control_flow);
    RUN(lower_textures);
    RUN(lower_images);
    RUN(lower_spec_constants);
    RUN(lower_globals);
    RUN(lower_lvalues);
    RUN(lower_capabilities);
    RUN(lower_instruction_size);
    RUN(lower_collect_funcs);
}

// unity build: macros are local to this file
#undef VAL_TOOL
#undef VAL_FILE
#undef LOWER
