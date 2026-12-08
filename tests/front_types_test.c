// LLM maintained
#include "test.h"
#include "front/types.h"

TEST(types_builtin_names) {
    static const char* valid[] = {
        "void", "bool", "int", "uint", "float", "double",
        "vec2", "vec4", "dvec3", "bvec2", "ivec4", "uvec3", "i64vec2", "u64vec4", "int64_t", "uint64_t",
        "mat2", "mat4", "mat2x3", "mat4x4", "dmat3", "dmat3x2",
        "sampler", "samplerShadow", "sampler2D", "isampler3D", "usamplerCube", "sampler2DShadow",
        "samplerCubeArrayShadow", "sampler2DRectShadow", "sampler1DArrayShadow", "sampler2DMSArray",
        "samplerBuffer", "usampler2DRect",
        "texture2D", "itexture2DArray", "utextureCube", "texture2DMS", "textureBuffer", "texture1D",
        "image2D", "iimage3D", "uimageBuffer", "image2DMSArray", "imageCubeArray",
        "subpassInput", "isubpassInputMS", "usubpassInput",
    };
    for (int i = 0; i < SKCC_COUNTOF(valid); i++) {
        if (!types_is_builtin_name(str_from_cstr(valid[i]))) {
            test_failf(__FILE__, __LINE__, "expected type name: %s", valid[i]);
            return;
        }
    }
    static const char* invalid[] = {
        "vec1", "vec5", "mat1", "mat5", "mat2x5", "mat2x", "bmat2", "imat2",
        "sampler2DMSShadow", "samplerBufferShadow", "sampler3DShadow", "isampler2DShadow",
        "texture2DShadow", "image2DShadow", "isampler", "itexture", "subpassInputArray",
        "atomic_uint", "half", "S", "image", "mage2D",
    };
    for (int i = 0; i < SKCC_COUNTOF(invalid); i++) {
        if (types_is_builtin_name(str_from_cstr(invalid[i]))) {
            test_failf(__FILE__, __LINE__, "not a type name: %s", invalid[i]);
            return;
        }
    }
}

static types_t ts;

static void init(void) {
    types_init(&ts, t_arena());
}

static str_t name_of(const type_t* t) {
    return types_name(t_arena(), t);
}

TEST(types_unique) {
    init();
    T_ASSERT(types_vector(&ts, TYPE_FLOAT, 4) == types_from_name(&ts, STR("vec4")));
    T_ASSERT(types_vector(&ts, TYPE_FLOAT, 1) == types_scalar(&ts, TYPE_FLOAT));
    T_ASSERT(types_matrix(&ts, TYPE_FLOAT, 4, 4) == types_from_name(&ts, STR("mat4x4")));
    T_ASSERT(types_matrix(&ts, TYPE_DOUBLE, 2, 3) == types_from_name(&ts, STR("dmat2x3")));
    const type_t* a = types_array(&ts, types_scalar(&ts, TYPE_INT), 3);
    T_ASSERT(a == types_array(&ts, types_scalar(&ts, TYPE_INT), 3));
    T_ASSERT(a != types_array(&ts, types_scalar(&ts, TYPE_INT), 4));
    T_ASSERT(types_from_name(&ts, STR("sampler2D")) == types_opaque(&ts, TYPE_SAMPLED, TYPE_FLOAT, DIM_2D, false, false, false));
    T_ASSERT(types_from_name(&ts, STR("int64_t")) == 0);
    T_ASSERT(types_from_name(&ts, STR("Foo")) == 0);
    type_t* s1 = types_new_struct(&ts, STR("S"), 1);
    type_t* s2 = types_new_struct(&ts, STR("S"), 1);
    T_ASSERT(s1 != s2);
}

TEST(types_names) {
    init();
    static const char* names[] = {
        "float", "bvec3", "ivec2", "uvec4", "dvec2", "mat3", "mat2x4", "dmat4", "sampler", "samplerShadow",
        "sampler2D", "isampler2DArray", "usamplerCube", "sampler2DShadow", "samplerCubeArrayShadow",
        "sampler2DMSArray", "samplerBuffer", "sampler2DRect", "texture3D", "utexture2DMS", "image2D",
        "iimageBuffer", "uimageCubeArray", "subpassInput", "isubpassInputMS",
    };
    for (int i = 0; i < SKCC_COUNTOF(names); i++) {
        const type_t* t = types_from_name(&ts, str_from_cstr(names[i]));
        T_ASSERT(t);
        T_EQ_CSTR(name_of(t), names[i]);
    }
    const type_t* aa = types_array(&ts, types_array(&ts, types_scalar(&ts, TYPE_FLOAT), 3), 2);
    T_EQ_CSTR(name_of(aa), "float[2][3]");
    T_EQ_CSTR(name_of(types_array(&ts, types_from_name(&ts, STR("vec4")), 0)), "vec4[]");
}

TEST(types_queries) {
    init();
    const type_t* v3 = types_from_name(&ts, STR("vec3"));
    const type_t* m23 = types_from_name(&ts, STR("mat2x3"));
    T_EQ_INT(types_components(m23), 6);
    T_EQ_INT(types_rows(m23), 3);
    T_EQ_INT(types_cols(m23), 2);
    T_ASSERT(types_index_result(m23) == v3);
    T_ASSERT(types_with_base(&ts, v3, TYPE_INT) == types_from_name(&ts, STR("ivec3")));
    T_ASSERT(types_is_integer(types_from_name(&ts, STR("uvec2"))));
    T_ASSERT(!types_is_integer(types_from_name(&ts, STR("bvec2"))));
    T_ASSERT(types_is_float(m23));
    T_ASSERT(!types_is_numeric(types_from_name(&ts, STR("bool"))));
    type_t* s = types_new_struct(&ts, STR("S"), 2);
    s->members[0].type = v3;
    s->members[1].type = types_array(&ts, types_scalar(&ts, TYPE_INT), 0);
    T_ASSERT(types_has_unsized(s));
    T_ASSERT(types_contains_kind(s, TYPE_INT));
    T_EQ_INT(types_flat_size(s), -1);
    s->members[1].type = types_array(&ts, types_scalar(&ts, TYPE_INT), 2);
    T_EQ_INT(types_flat_size(s), 5);
    T_ASSERT(types_flat_kind(s, 4) == TYPE_INT);
    T_ASSERT(types_flat_kind(s, 1) == TYPE_FLOAT);
    T_ASSERT(types_contains_opaque(types_array(&ts, types_from_name(&ts, STR("image2D")), 2)));
}

TEST(types_conversions) {
    init();
    const type_t* i = types_scalar(&ts, TYPE_INT);
    const type_t* u = types_scalar(&ts, TYPE_UINT);
    const type_t* f = types_scalar(&ts, TYPE_FLOAT);
    const type_t* d = types_scalar(&ts, TYPE_DOUBLE);
    const type_t* b = types_scalar(&ts, TYPE_BOOL);
    T_EQ_INT(types_conversion_rank(i, i), 0);
    T_EQ_INT(types_conversion_rank(f, d), 1);
    T_EQ_INT(types_conversion_rank(i, f), 2);
    T_EQ_INT(types_conversion_rank(u, f), 2);
    T_EQ_INT(types_conversion_rank(i, u), 3);
    T_EQ_INT(types_conversion_rank(i, d), 4);
    T_EQ_INT(types_conversion_rank(u, i), -1);
    T_EQ_INT(types_conversion_rank(f, i), -1);
    T_EQ_INT(types_conversion_rank(b, i), -1);
    T_EQ_INT(types_conversion_rank(types_from_name(&ts, STR("ivec3")), types_from_name(&ts, STR("vec3"))), 2);
    T_EQ_INT(types_conversion_rank(types_from_name(&ts, STR("ivec3")), types_from_name(&ts, STR("vec4"))), -1);
    T_EQ_INT(types_conversion_rank(types_from_name(&ts, STR("mat3")), types_from_name(&ts, STR("dmat3"))), 1);
    T_EQ_INT(types_conversion_rank(f, types_from_name(&ts, STR("vec2"))), -1);
    T_ASSERT(!types_can_convert(types_array(&ts, i, 2), types_array(&ts, f, 2)));
}

TEST(types_std_layout) {
    init();
    const type_t* f = types_scalar(&ts, TYPE_FLOAT);
    const type_t* v3 = types_from_name(&ts, STR("vec3"));
    const type_t* m4 = types_from_name(&ts, STR("mat4"));
    type_layout_t l = types_layout(v3, LAYOUT_STD140, false);
    T_EQ_INT(l.size, 12);
    T_EQ_INT(l.align, 16);
    // float[4]: std140 stride 16, std430 stride 4
    l = types_layout(types_array(&ts, f, 4), LAYOUT_STD140, false);
    T_EQ_INT(l.array_stride, 16);
    T_EQ_INT(l.size, 64);
    l = types_layout(types_array(&ts, f, 4), LAYOUT_STD430, false);
    T_EQ_INT(l.array_stride, 4);
    T_EQ_INT(l.size, 16);
    l = types_layout(m4, LAYOUT_STD140, false);
    T_EQ_INT(l.matrix_stride, 16);
    T_EQ_INT(l.size, 64);
    // mat2x3 column major: 2 columns of vec3; row major: 3 rows of vec2
    const type_t* m23 = types_from_name(&ts, STR("mat2x3"));
    l = types_layout(m23, LAYOUT_STD430, false);
    T_EQ_INT(l.matrix_stride, 16);
    T_EQ_INT(l.size, 32);
    l = types_layout(m23, LAYOUT_STD430, true);
    T_EQ_INT(l.matrix_stride, 8);
    T_EQ_INT(l.size, 24);
    // struct { vec3 a; float b; }: 16 bytes in both rules
    type_t* s = types_new_struct(&ts, STR("S"), 2);
    s->members[0].type = v3;
    s->members[1].type = f;
    T_EQ_INT(types_layout(s, LAYOUT_STD140, false).size, 16);
    T_EQ_INT(types_layout(s, LAYOUT_STD430, false).size, 16);
    // struct { float a; }: std140 rounds up to 16
    type_t* s2 = types_new_struct(&ts, STR("S2"), 1);
    s2->members[0].type = f;
    T_EQ_INT(types_layout(s2, LAYOUT_STD140, false).size, 16);
    T_EQ_INT(types_layout(s2, LAYOUT_STD430, false).size, 4);
    T_EQ_INT(types_layout(types_from_name(&ts, STR("dvec3")), LAYOUT_STD430, false).align, 32);
}

TEST(types_consts) {
    init();
    const_val_t* c = types_new_const(t_arena(), types_from_name(&ts, STR("vec2")));
    c->v[0].f = 1.0f;
    c->v[1].f = 2.5f;
    strbuf_t sb;
    sb_init(&sb, t_arena());
    types_put_const(&sb, c);
    T_EQ_CSTR(sb_str(&sb), "vec2(1.0, 2.5)");
    scalar_val_t v;
    v.f = -2.7f;
    T_EQ_INT(types_val_convert(TYPE_FLOAT, TYPE_INT, v).i, -2);
    v.i = -1;
    T_EQ_INT(types_val_convert(TYPE_INT, TYPE_UINT, v).u, 0xFFFFFFFFu);
    T_ASSERT(types_val_convert(TYPE_INT, TYPE_BOOL, v).b);
    v.u = 3;
    T_ASSERT(types_val_convert(TYPE_UINT, TYPE_DOUBLE, v).d == 3.0);
}

void suite_front_types(void) {
    RUN(types_builtin_names);
    RUN(types_unique);
    RUN(types_names);
    RUN(types_queries);
    RUN(types_conversions);
    RUN(types_std_layout);
    RUN(types_consts);
}
