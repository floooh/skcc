// LLM maintained
// backend dispatch tests (back/back), see .claude/spec/07-backends.md.
#include "test.h"
#include "pipe.h"

static pipe_t p;

TEST(back_all_slangs) {
    // back_gen gives output for each target language
    uint32_t all = 0;
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        all |= SLANG_BIT(sl);
    }
    T_EQ_CSTR(pipe_run(&p,
        "@vs vs\nin vec4 pos;\nvoid main() { gl_Position = pos; }\n@end\n"
        "@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n"
        "@program p vs fs\n", all, PIPE_BACKEND), "");
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        T_ASSERT(pipe_source(&p, (slang_t)sl, "vs").len > 0);
        T_ASSERT(pipe_source(&p, (slang_t)sl, "fs").len > 0);
    }
    T_ASSERT(pipe_has(pipe_source(&p, SLANG_HLSL5, "vs"), "SV_Position"));
    T_ASSERT(pipe_has(pipe_source(&p, SLANG_METAL_IOS, "fs"), "fragment main0_out main0("));
    T_ASSERT(pipe_has(pipe_source(&p, SLANG_WGSL, "vs"), "@vertex"));
    T_EQ_INT(((const uint32_t*)pipe_source(&p, SLANG_SPIRV_VK, "fs").ptr)[0], SPV_MAGIC);
    T_ASSERT(pipe_src_valid(&p));
}

void suite_back_back(void) {
    RUN(back_all_slangs);
}
