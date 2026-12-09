// LLM maintained
#include "test.h"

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
    for (int i = 0; i < _SKCC_COUNTOF(valid); i++) {
        if (!_skcc_types_is_builtin_name(_skcc_str_from_cstr(valid[i]))) {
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
    for (int i = 0; i < _SKCC_COUNTOF(invalid); i++) {
        if (_skcc_types_is_builtin_name(_skcc_str_from_cstr(invalid[i]))) {
            test_failf(__FILE__, __LINE__, "not a type name: %s", invalid[i]);
            return;
        }
    }
}

static _skcc_types_t types_ts;

static void types_init(void) {
    _skcc_types_init(&types_ts, t_arena());
}

static _skcc_str_t name_of(const _skcc_type_t* t) {
    return _skcc_types_name(t_arena(), t);
}

TEST(types_unique) {
    types_init();
    T_ASSERT(_skcc_types_vector(&types_ts, _SKCC_TYPE_FLOAT, 4) == _skcc_types_from_name(&types_ts, _SKCC_STR("vec4")));
    T_ASSERT(_skcc_types_vector(&types_ts, _SKCC_TYPE_FLOAT, 1) == _skcc_types_scalar(&types_ts, _SKCC_TYPE_FLOAT));
    T_ASSERT(_skcc_types_matrix(&types_ts, _SKCC_TYPE_FLOAT, 4, 4) == _skcc_types_from_name(&types_ts, _SKCC_STR("mat4x4")));
    T_ASSERT(_skcc_types_matrix(&types_ts, _SKCC_TYPE_DOUBLE, 2, 3) == _skcc_types_from_name(&types_ts, _SKCC_STR("dmat2x3")));
    const _skcc_type_t* a = _skcc_types_array(&types_ts, _skcc_types_scalar(&types_ts, _SKCC_TYPE_INT), 3);
    T_ASSERT(a == _skcc_types_array(&types_ts, _skcc_types_scalar(&types_ts, _SKCC_TYPE_INT), 3));
    T_ASSERT(a != _skcc_types_array(&types_ts, _skcc_types_scalar(&types_ts, _SKCC_TYPE_INT), 4));
    T_ASSERT(_skcc_types_from_name(&types_ts, _SKCC_STR("sampler2D")) == _skcc_types_opaque(&types_ts, _SKCC_TYPE_SAMPLED, _SKCC_TYPE_FLOAT, (_skcc_type_opaque_t){ .dim = _SKCC_DIM_2D }));
    T_ASSERT(_skcc_types_from_name(&types_ts, _SKCC_STR("int64_t")) == 0);
    T_ASSERT(_skcc_types_from_name(&types_ts, _SKCC_STR("Foo")) == 0);
    _skcc_type_t* s1 = _skcc_types_new_struct(&types_ts, _SKCC_STR("S"), 1);
    _skcc_type_t* s2 = _skcc_types_new_struct(&types_ts, _SKCC_STR("S"), 1);
    T_ASSERT(s1 != s2);
}

TEST(types_names) {
    types_init();
    static const char* names[] = {
        "float", "bvec3", "ivec2", "uvec4", "dvec2", "mat3", "mat2x4", "dmat4", "sampler", "samplerShadow",
        "sampler2D", "isampler2DArray", "usamplerCube", "sampler2DShadow", "samplerCubeArrayShadow",
        "sampler2DMSArray", "samplerBuffer", "sampler2DRect", "texture3D", "utexture2DMS", "image2D",
        "iimageBuffer", "uimageCubeArray", "subpassInput", "isubpassInputMS",
    };
    for (int i = 0; i < _SKCC_COUNTOF(names); i++) {
        const _skcc_type_t* t = _skcc_types_from_name(&types_ts, _skcc_str_from_cstr(names[i]));
        T_ASSERT(t);
        T_EQ_CSTR(name_of(t), names[i]);
    }
    const _skcc_type_t* aa = _skcc_types_array(&types_ts, _skcc_types_array(&types_ts, _skcc_types_scalar(&types_ts, _SKCC_TYPE_FLOAT), 3), 2);
    T_EQ_CSTR(name_of(aa), "float[2][3]");
    T_EQ_CSTR(name_of(_skcc_types_array(&types_ts, _skcc_types_from_name(&types_ts, _SKCC_STR("vec4")), 0)), "vec4[]");
}

TEST(types_queries) {
    types_init();
    const _skcc_type_t* v3 = _skcc_types_from_name(&types_ts, _SKCC_STR("vec3"));
    const _skcc_type_t* m23 = _skcc_types_from_name(&types_ts, _SKCC_STR("mat2x3"));
    T_EQ_INT(_skcc_types_components(m23), 6);
    T_EQ_INT(_skcc_types_rows(m23), 3);
    T_EQ_INT(_skcc_types_cols(m23), 2);
    T_ASSERT(_skcc_types_index_result(m23) == v3);
    T_ASSERT(_skcc_types_with_base(&types_ts, v3, _SKCC_TYPE_INT) == _skcc_types_from_name(&types_ts, _SKCC_STR("ivec3")));
    T_ASSERT(_skcc_types_is_integer(_skcc_types_from_name(&types_ts, _SKCC_STR("uvec2"))));
    T_ASSERT(!_skcc_types_is_integer(_skcc_types_from_name(&types_ts, _SKCC_STR("bvec2"))));
    T_ASSERT(_skcc_types_is_float(m23));
    T_ASSERT(!_skcc_types_is_numeric(_skcc_types_from_name(&types_ts, _SKCC_STR("bool"))));
    _skcc_type_t* s = _skcc_types_new_struct(&types_ts, _SKCC_STR("S"), 2);
    s->members[0].type = v3;
    s->members[1].type = _skcc_types_array(&types_ts, _skcc_types_scalar(&types_ts, _SKCC_TYPE_INT), 0);
    T_ASSERT(_skcc_types_has_unsized(s));
    T_ASSERT(_skcc_types_contains_kind(s, _SKCC_TYPE_INT));
    T_EQ_INT(_skcc_types_flat_size(s), -1);
    s->members[1].type = _skcc_types_array(&types_ts, _skcc_types_scalar(&types_ts, _SKCC_TYPE_INT), 2);
    T_EQ_INT(_skcc_types_flat_size(s), 5);
    T_ASSERT(_skcc_types_flat_kind(s, 4) == _SKCC_TYPE_INT);
    T_ASSERT(_skcc_types_flat_kind(s, 1) == _SKCC_TYPE_FLOAT);
    T_ASSERT(_skcc_types_contains_opaque(_skcc_types_array(&types_ts, _skcc_types_from_name(&types_ts, _SKCC_STR("image2D")), 2)));
}

TEST(types_conversions) {
    types_init();
    const _skcc_type_t* i = _skcc_types_scalar(&types_ts, _SKCC_TYPE_INT);
    const _skcc_type_t* u = _skcc_types_scalar(&types_ts, _SKCC_TYPE_UINT);
    const _skcc_type_t* f = _skcc_types_scalar(&types_ts, _SKCC_TYPE_FLOAT);
    const _skcc_type_t* d = _skcc_types_scalar(&types_ts, _SKCC_TYPE_DOUBLE);
    const _skcc_type_t* b = _skcc_types_scalar(&types_ts, _SKCC_TYPE_BOOL);
    T_EQ_INT(_skcc_types_conversion_rank(i, i), 0);
    T_EQ_INT(_skcc_types_conversion_rank(f, d), 1);
    T_EQ_INT(_skcc_types_conversion_rank(i, f), 2);
    T_EQ_INT(_skcc_types_conversion_rank(u, f), 2);
    T_EQ_INT(_skcc_types_conversion_rank(i, u), 3);
    T_EQ_INT(_skcc_types_conversion_rank(i, d), 4);
    T_EQ_INT(_skcc_types_conversion_rank(u, i), -1);
    T_EQ_INT(_skcc_types_conversion_rank(f, i), -1);
    T_EQ_INT(_skcc_types_conversion_rank(b, i), -1);
    T_EQ_INT(_skcc_types_conversion_rank(_skcc_types_from_name(&types_ts, _SKCC_STR("ivec3")), _skcc_types_from_name(&types_ts, _SKCC_STR("vec3"))), 2);
    T_EQ_INT(_skcc_types_conversion_rank(_skcc_types_from_name(&types_ts, _SKCC_STR("ivec3")), _skcc_types_from_name(&types_ts, _SKCC_STR("vec4"))), -1);
    T_EQ_INT(_skcc_types_conversion_rank(_skcc_types_from_name(&types_ts, _SKCC_STR("mat3")), _skcc_types_from_name(&types_ts, _SKCC_STR("dmat3"))), 1);
    T_EQ_INT(_skcc_types_conversion_rank(f, _skcc_types_from_name(&types_ts, _SKCC_STR("vec2"))), -1);
    T_ASSERT(!_skcc_types_can_convert(_skcc_types_array(&types_ts, i, 2), _skcc_types_array(&types_ts, f, 2)));
}

TEST(types_std_layout) {
    types_init();
    const _skcc_type_t* f = _skcc_types_scalar(&types_ts, _SKCC_TYPE_FLOAT);
    const _skcc_type_t* v3 = _skcc_types_from_name(&types_ts, _SKCC_STR("vec3"));
    const _skcc_type_t* m4 = _skcc_types_from_name(&types_ts, _SKCC_STR("mat4"));
    _skcc_type_layout_t l = _skcc_types_layout(v3, _SKCC_LAYOUT_STD140, false);
    T_EQ_INT(l.size, 12);
    T_EQ_INT(l.align, 16);
    // float[4]: std140 stride 16, std430 stride 4
    l = _skcc_types_layout(_skcc_types_array(&types_ts, f, 4), _SKCC_LAYOUT_STD140, false);
    T_EQ_INT(l.array_stride, 16);
    T_EQ_INT(l.size, 64);
    l = _skcc_types_layout(_skcc_types_array(&types_ts, f, 4), _SKCC_LAYOUT_STD430, false);
    T_EQ_INT(l.array_stride, 4);
    T_EQ_INT(l.size, 16);
    l = _skcc_types_layout(m4, _SKCC_LAYOUT_STD140, false);
    T_EQ_INT(l.matrix_stride, 16);
    T_EQ_INT(l.size, 64);
    // mat2x3 column major: 2 columns of vec3; row major: 3 rows of vec2
    const _skcc_type_t* m23 = _skcc_types_from_name(&types_ts, _SKCC_STR("mat2x3"));
    l = _skcc_types_layout(m23, _SKCC_LAYOUT_STD430, false);
    T_EQ_INT(l.matrix_stride, 16);
    T_EQ_INT(l.size, 32);
    l = _skcc_types_layout(m23, _SKCC_LAYOUT_STD430, true);
    T_EQ_INT(l.matrix_stride, 8);
    T_EQ_INT(l.size, 24);
    // struct { vec3 a; float b; }: 16 bytes in both rules
    _skcc_type_t* s = _skcc_types_new_struct(&types_ts, _SKCC_STR("S"), 2);
    s->members[0].type = v3;
    s->members[1].type = f;
    T_EQ_INT(_skcc_types_layout(s, _SKCC_LAYOUT_STD140, false).size, 16);
    T_EQ_INT(_skcc_types_layout(s, _SKCC_LAYOUT_STD430, false).size, 16);
    // struct { float a; }: std140 rounds up to 16
    _skcc_type_t* s2 = _skcc_types_new_struct(&types_ts, _SKCC_STR("S2"), 1);
    s2->members[0].type = f;
    T_EQ_INT(_skcc_types_layout(s2, _SKCC_LAYOUT_STD140, false).size, 16);
    T_EQ_INT(_skcc_types_layout(s2, _SKCC_LAYOUT_STD430, false).size, 4);
    T_EQ_INT(_skcc_types_layout(_skcc_types_from_name(&types_ts, _SKCC_STR("dvec3")), _SKCC_LAYOUT_STD430, false).align, 32);
}

TEST(types_consts) {
    types_init();
    _skcc_const_val_t* c = _skcc_types_new_const(t_arena(), _skcc_types_from_name(&types_ts, _SKCC_STR("vec2")));
    c->v[0].f = 1.0f;
    c->v[1].f = 2.5f;
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_types_put_const(&sb, c);
    T_EQ_CSTR(_skcc_sb_str(&sb), "vec2(1.0, 2.5)");
    _skcc_scalar_val_t v;
    v.f = -2.7f;
    T_EQ_INT(_skcc_types_val_convert(_SKCC_TYPE_FLOAT, _SKCC_TYPE_INT, v).i, -2);
    v.i = -1;
    T_EQ_INT(_skcc_types_val_convert(_SKCC_TYPE_INT, _SKCC_TYPE_UINT, v).u, 0xFFFFFFFFu);
    T_ASSERT(_skcc_types_val_convert(_SKCC_TYPE_INT, _SKCC_TYPE_BOOL, v).b);
    v.u = 3;
    T_ASSERT(_skcc_types_val_convert(_SKCC_TYPE_UINT, _SKCC_TYPE_DOUBLE, v).d == 3.0);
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
