// LLM maintained
#include "test.h"

TEST(diag_files) {
    _skcc_diag_t d;
    _skcc_diag_init(&d, t_arena());
    T_EQ_CSTR(_skcc_diag_file_path(&d, _SKCC_DIAG_FILE_SKCC), "<skcc>");
    int f = _skcc_diag_add_file(&d, _SKCC_STR("a.glsl"));
    T_EQ_INT(f, 1);
    T_EQ_INT(_skcc_diag_add_file(&d, _SKCC_STR("a.glsl")), 1);
    T_EQ_INT(_skcc_diag_add_file(&d, _SKCC_STR("b.glsl")), 2);
}

TEST(diag_format_gcc_msvc) {
    _skcc_diag_t d;
    _skcc_diag_init(&d, t_arena());
    int f = _skcc_diag_add_file(&d, _SKCC_STR("dir/a.glsl"));
    _skcc_src_loc_t loc = { f, 12, 5 };
    _skcc_diag_error(&d, loc, "bad %s", "thing");
    _skcc_diag_warning(&d, loc, "hmm");
    T_EQ_INT(d.num_errors, 1);
    T_EQ_INT(d.msgs.len, 2);
    T_EQ_CSTR(_skcc_diag_format(&d, &d.msgs.items[0], t_arena()), "dir/a.glsl:12:5: error: bad thing");
    T_EQ_CSTR(_skcc_diag_format(&d, &d.msgs.items[1], t_arena()), "dir/a.glsl:12:5: warning: hmm");
    d.fmt = _SKCC_DIAG_FMT_MSVC;
    T_EQ_CSTR(_skcc_diag_format(&d, &d.msgs.items[0], t_arena()), "dir/a.glsl(12): error: bad thing");
}

TEST(diag_max_errors) {
    _skcc_diag_t d;
    _skcc_diag_init(&d, t_arena());
    _skcc_src_loc_t loc = { 0, 1, 1 };
    for (int i = 0; i < _SKCC_DIAG_MAX_ERRORS + 10; i++) {
        _skcc_diag_error(&d, loc, "e");
    }
    T_EQ_INT(d.num_errors, _SKCC_DIAG_MAX_ERRORS + 10);
    T_EQ_INT(d.msgs.len, _SKCC_DIAG_MAX_ERRORS);
}

void suite_base_diag(void) {
    RUN(diag_files);
    RUN(diag_format_gcc_msvc);
    RUN(diag_max_errors);
}
