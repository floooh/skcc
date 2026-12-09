// LLM maintained
// tests/configs.sh: skcc.h with a subset of the backends (SKCC_ENABLE_*).
// An enabled shader language compiles, a language of a backend that is not
// enabled gives the error "shader language '...' is not enabled (...)".
#include <stdio.h>
#include <string.h>
#define SKCC_IMPL
#include "skcc.h"

#if defined(SKCC_ENABLE_GLSL)
#define CFG_GLSL true
#else
#define CFG_GLSL false
#endif
#if defined(SKCC_ENABLE_HLSL)
#define CFG_HLSL true
#else
#define CFG_HLSL false
#endif
#if defined(SKCC_ENABLE_MSL)
#define CFG_MSL true
#else
#define CFG_MSL false
#endif
#if defined(SKCC_ENABLE_WGSL)
#define CFG_WGSL true
#else
#define CFG_WGSL false
#endif
#if defined(SKCC_ENABLE_SPIRV_VK)
#define CFG_SPIRV_VK true
#else
#define CFG_SPIRV_VK false
#endif

static const char* cfg_src =
    "@vs vs\n"
    "in vec4 pos;\n"
    "void main() { gl_Position = pos; }\n"
    "@end\n"
    "@fs fs\n"
    "out vec4 frag_color;\n"
    "void main() { frag_color = vec4(1.0); }\n"
    "@end\n"
    "@program prog vs fs\n";

typedef struct {
    const char* define;
    bool enabled;
    skcc_slangs_t slangs;
    skcc_slang_t slang;
} cfg_backend_t;

int main(void) {
    const cfg_backend_t backends[] = {
        { .define = "SKCC_ENABLE_GLSL", .enabled = CFG_GLSL, .slangs = { .glsl430 = true }, .slang = SKCC_SLANG_GLSL430 },
        { .define = "SKCC_ENABLE_HLSL", .enabled = CFG_HLSL, .slangs = { .hlsl5 = true }, .slang = SKCC_SLANG_HLSL5 },
        { .define = "SKCC_ENABLE_MSL", .enabled = CFG_MSL, .slangs = { .metal_macos = true }, .slang = SKCC_SLANG_METAL_MACOS },
        { .define = "SKCC_ENABLE_WGSL", .enabled = CFG_WGSL, .slangs = { .wgsl = true }, .slang = SKCC_SLANG_WGSL },
        { .define = "SKCC_ENABLE_SPIRV_VK", .enabled = CFG_SPIRV_VK, .slangs = { .spirv_vk = true }, .slang = SKCC_SLANG_SPIRV_VK },
    };
    int failed = 0;
    skcc_setup(&(skcc_desc_t){0});
    for (size_t i = 0; i < sizeof(backends) / sizeof(backends[0]); i++) {
        const cfg_backend_t* b = &backends[i];
        const bool ok = skcc_compile(&(skcc_compile_desc_t){ .source = cfg_src, .slangs = b->slangs });
        if (b->enabled) {
            if (!ok || !skcc_shader("prog", b->slang).valid) {
                printf("%s: enabled, but the compile failed: %s\n", b->define, skcc_message(0).text ? skcc_message(0).text : "");
                failed++;
            }
        } else {
            const char* text = skcc_message(0).text;
            if (ok || (skcc_num_messages() != 1) || !text || !strstr(text, "is not enabled") || !strstr(text, b->define)) {
                printf("%s: not enabled, but no 'not enabled' error: %s\n", b->define, text ? text : "");
                failed++;
            }
        }
    }
    skcc_shutdown();
    return (failed == 0) ? 0 : 1;
}
