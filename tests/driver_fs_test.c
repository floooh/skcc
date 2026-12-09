// LLM maintained
#include "test.h"

TEST(fs_paths) {
    T_EQ_CSTR(_skcc_str_path_dirname(_SKCC_STR("a/b/c.glsl")), "a/b");
    T_EQ_CSTR(_skcc_str_path_dirname(_SKCC_STR("c.glsl")), "");
    T_EQ_CSTR(_skcc_str_path_dirname(_SKCC_STR("/c.glsl")), "/");
    T_EQ_CSTR(_skcc_str_path_dirname(_SKCC_STR("a\\c.glsl")), "a");
    T_EQ_CSTR(_skcc_str_path_join(t_arena(), _SKCC_STR("a/b"), _SKCC_STR("x.glsl")), "a/b/x.glsl");
    T_EQ_CSTR(_skcc_str_path_join(t_arena(), _SKCC_STR("a/b/"), _SKCC_STR("x.glsl")), "a/b/x.glsl");
    T_EQ_CSTR(_skcc_str_path_join(t_arena(), _SKCC_STR(""), _SKCC_STR("x.glsl")), "x.glsl");
    T_EQ_CSTR(_skcc_str_path_join(t_arena(), _SKCC_STR("a"), _SKCC_STR("/abs/x.glsl")), "/abs/x.glsl");
}

TEST(fs_read_write) {
    _skcc_str_t path = _SKCC_STR(SKCC_TEST_DIR "/../.fibs/skcc-fs-test.txt");
    T_ASSERT(fs_write_file(path, "hello\n", 6));
    _skcc_input_read_t f = fs_read_file(t_arena(), path);
    T_ASSERT(f.ok);
    _skcc_str_t content = f.text;
    T_EQ_CSTR(content, "hello\n");
    T_ASSERT(content.ptr[content.len] == 0);
    remove(_skcc_str_cstr(t_arena(), path));
    T_ASSERT(!fs_read_file(t_arena(), path).ok);
}

void suite_driver_fs(void) {
    RUN(fs_paths);
    RUN(fs_read_write);
}
