// LLM maintained
// driver tests (driver/driver.c): tool runs from the options to the output
// files, see doc/spec/09-cli.md.
#include "test.h"
#include "driver/cli.h"
#include "driver/driver.h"
#include "driver/fs.h"
#include <stdio.h>
#include <string.h>

#define DRV_DIR SKCC_TEST_DIR "/../.fibs/"
#define DRV_INPUT DRV_DIR "skcc-driver-test.glsl"
#define DRV_OUT DRV_DIR "skcc-driver-test"

static const char* drv_src =
    "@vs vs\n"
    "in vec4 pos;\n"
    "void main() { gl_Position = pos; }\n"
    "@end\n"
    "@fs fs\n"
    "out vec4 frag_color;\n"
    "void main() { frag_color = vec4(1.0); }\n"
    "@end\n"
    "@program prog vs fs\n";

// writes the input file, returns the options of a glsl410 run
static options_t drv_opts(const char* src, format_t format) {
    options_t o;
    memset(&o, 0, sizeof(o));
    fs_write_file(_SKCC_STR(DRV_INPUT), src, strlen(src));
    o.input = _SKCC_STR(DRV_INPUT);
    o.output = _SKCC_STR(DRV_OUT);
    o.slangs = _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410);
    o.format = format;
    o.genver = 1;
    o.no_log_cmdline = true;
    return o;
}

static bool drv_file_has(const char* path, const char* text) {
    _skcc_input_read_t f = fs_read_file(t_arena(), _skcc_str_from_cstr(path));
    if (!f.ok) {
        return false;
    }
    _skcc_str_t s = f.text;
    const size_t n = strlen(text);
    for (int i = 0; (i + (int)n) <= s.len; i++) {
        if (memcmp(s.ptr + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

TEST(driver_formats) {
    options_t o = drv_opts(drv_src, FORMAT_SOKOL);
    T_EQ_INT(driver_run(&o), SKCC_EXIT_OK);
    T_ASSERT(drv_file_has(DRV_OUT, "prog_shader_desc(sg_backend backend)"));
    o = drv_opts(drv_src, FORMAT_SOKOL_ZIG);
    T_EQ_INT(driver_run(&o), SKCC_EXIT_OK);
    T_ASSERT(drv_file_has(DRV_OUT, "pub fn progShaderDesc(backend: sg.Backend) sg.ShaderDesc"));
    o = drv_opts(drv_src, FORMAT_BARE_YAML);
    T_EQ_INT(driver_run(&o), SKCC_EXIT_OK);
    T_ASSERT(drv_file_has(DRV_OUT "_reflection.yaml", "name: prog"));
    T_ASSERT(drv_file_has(DRV_OUT "_prog_glsl410_vertex.glsl", "#version 410"));
}

TEST(driver_save_spirv) {
    options_t o = drv_opts(drv_src, FORMAT_SOKOL);
    o.save_spirv = true;
    T_EQ_INT(driver_run(&o), SKCC_EXIT_OK);
    _skcc_input_read_t f = fs_read_file(t_arena(), _SKCC_STR(DRV_OUT "_vs_glsl410.spv"));
    T_ASSERT(f.ok);
    _skcc_str_t spv = f.text;
    T_ASSERT(spv.len > 20);
    uint32_t magic;
    memcpy(&magic, spv.ptr, sizeof(magic));
    T_EQ_INT(magic, 0x07230203);
    T_ASSERT(fs_read_file(t_arena(), _SKCC_STR(DRV_OUT "_fs_glsl410.spv")).ok);
}

TEST(driver_save_spirv_error) {
    // a compile with errors writes no intermediate SPIR-V files (also not for the stage without errors)
    remove(DRV_OUT "_vs_glsl410.spv");
    remove(DRV_OUT "_fs_glsl410.spv");
    options_t o = drv_opts("@vs vs\nvoid main() { gl_Position = undeclared; }\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program prog vs fs\n", FORMAT_SOKOL);
    o.save_spirv = true;
    T_EQ_INT(driver_run(&o), SKCC_EXIT_USER_ERROR);
    T_ASSERT(!fs_read_file(t_arena(), _SKCC_STR(DRV_OUT "_vs_glsl410.spv")).ok);
    T_ASSERT(!fs_read_file(t_arena(), _SKCC_STR(DRV_OUT "_fs_glsl410.spv")).ok);
}

TEST(driver_user_error) {
    // prints one error message to stderr
    options_t o = drv_opts("@vs vs\nvoid main() { gl_Position = undeclared; }\n@end\n@fs fs\nout vec4 c;\nvoid main() { c = vec4(1.0); }\n@end\n@program prog vs fs\n", FORMAT_SOKOL);
    T_EQ_INT(driver_run(&o), SKCC_EXIT_USER_ERROR);
}

void suite_driver_driver(void) {
    RUN(driver_formats);
    RUN(driver_save_spirv);
    RUN(driver_save_spirv_error);
    RUN(driver_user_error);
}
