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

void suite_front_types(void) {
    RUN(types_builtin_names);
}
