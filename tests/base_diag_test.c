// LLM maintained
#include "test.h"
#include "base/diag.h"

TEST(diag_files) {
    diag_t d;
    diag_init(&d, t_arena());
    T_EQ_CSTR(diag_file_path(&d, DIAG_FILE_SKCC), "<skcc>");
    int f = diag_add_file(&d, STR("a.glsl"));
    T_EQ_INT(f, 1);
    T_EQ_INT(diag_add_file(&d, STR("a.glsl")), 1);
    T_EQ_INT(diag_add_file(&d, STR("b.glsl")), 2);
}

TEST(diag_format_gcc_msvc) {
    diag_t d;
    diag_init(&d, t_arena());
    int f = diag_add_file(&d, STR("dir/a.glsl"));
    src_loc_t loc = { f, 12, 5 };
    diag_error(&d, loc, "bad %s", "thing");
    diag_warning(&d, loc, "hmm");
    T_EQ_INT(d.num_errors, 1);
    T_EQ_INT(d.msgs.len, 2);
    T_EQ_CSTR(diag_format(&d, &d.msgs.items[0], t_arena()), "dir/a.glsl:12:5: error: bad thing");
    T_EQ_CSTR(diag_format(&d, &d.msgs.items[1], t_arena()), "dir/a.glsl:12:5: warning: hmm");
    d.fmt = DIAG_FMT_MSVC;
    T_EQ_CSTR(diag_format(&d, &d.msgs.items[0], t_arena()), "dir/a.glsl(12): error: bad thing");
}

TEST(diag_max_errors) {
    diag_t d;
    diag_init(&d, t_arena());
    src_loc_t loc = { 0, 1, 1 };
    for (int i = 0; i < DIAG_MAX_ERRORS + 10; i++) {
        diag_error(&d, loc, "e");
    }
    T_EQ_INT(d.num_errors, DIAG_MAX_ERRORS + 10);
    T_EQ_INT(d.msgs.len, DIAG_MAX_ERRORS);
}

void suite_base_diag(void) {
    RUN(diag_files);
    RUN(diag_format_gcc_msvc);
    RUN(diag_max_errors);
}
