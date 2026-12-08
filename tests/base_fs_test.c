// LLM maintained
#include "test.h"
#include "base/fs.h"

TEST(fs_paths) {
    T_EQ_CSTR(fs_dirname(STR("a/b/c.glsl")), "a/b");
    T_EQ_CSTR(fs_dirname(STR("c.glsl")), "");
    T_EQ_CSTR(fs_dirname(STR("/c.glsl")), "/");
    T_EQ_CSTR(fs_dirname(STR("a\\c.glsl")), "a");
    T_EQ_CSTR(fs_join(t_arena(), STR("a/b"), STR("x.glsl")), "a/b/x.glsl");
    T_EQ_CSTR(fs_join(t_arena(), STR("a/b/"), STR("x.glsl")), "a/b/x.glsl");
    T_EQ_CSTR(fs_join(t_arena(), STR(""), STR("x.glsl")), "x.glsl");
    T_EQ_CSTR(fs_join(t_arena(), STR("a"), STR("/abs/x.glsl")), "/abs/x.glsl");
}

TEST(fs_read_write) {
    str_t path = STR(SKCC_TEST_DIR "/../.fibs/skcc-fs-test.txt");
    T_ASSERT(fs_write_file(path, "hello\n", 6));
    str_t content;
    T_ASSERT(fs_read_file(t_arena(), path, &content));
    T_EQ_CSTR(content, "hello\n");
    T_ASSERT(content.ptr[content.len] == 0);
    remove(str_cstr(t_arena(), path));
    T_ASSERT(!fs_read_file(t_arena(), path, &content));
}

void suite_base_fs(void) {
    RUN(fs_paths);
    RUN(fs_read_write);
}
