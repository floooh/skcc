// LLM maintained
// skcc-test: runs all test suites. Usage: skcc-test [name-filter]
// unity build: skcc.h, the command line tool and all tests in one
// translation unit (the tests use the private parts of skcc.h)
#if defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L     // popen (driver/bytecode.c), setenv (tests)
#endif
// with a local sokol_gfx.h (fibs.ts: SKCC_SOKOL_DIR): test SKCC_SOKOL_GLUE
#if defined(SKCC_TEST_SOKOL)
#include "sokol_gfx.h"
#define SKCC_SOKOL_GLUE
#endif
#include "app/unity.h"
#include "test.h"
#include "pipe.c"
#include "back_back_test.c"
#include "back_glsl_test.c"
#include "back_hlsl_test.c"
#include "back_msl_test.c"
#include "back_spirv_vk_test.c"
#include "back_textgen_test.c"
#include "back_wgsl_test.c"
#include "base_base_test.c"
#include "base_arena_test.c"
#include "base_arr_test.c"
#include "base_map_test.c"
#include "base_diag_test.c"
#include "base_str_test.c"
#include "base_target_test.c"
#include "driver_bytecode_test.c"
#include "driver_cli_test.c"
#include "driver_driver_test.c"
#include "driver_fs_test.c"
#include "front_ast_test.c"
#include "front_builtins_test.c"
#include "front_input_test.c"
#include "front_lex_test.c"
#include "front_parse_test.c"
#include "front_pp_test.c"
#include "front_sema_test.c"
#include "front_types_test.c"
#include "opt_dce_test.c"
#include "opt_fold_test.c"
#include "opt_inline_test.c"
#include "opt_opt_test.c"
#include "out_bare_test.c"
#include "out_clang_test.c"
#include "out_common_test.c"
#include "out_out_test.c"
#include "out_yaml_test.c"
#include "out_zig_test.c"
#include "spirv_lower_test.c"
#include "spirv_reflect_test.c"
#include "spirv_slots_test.c"
#include "spirv_spv_test.c"
#include "skcc_api_test.c"
#include <stdarg.h>

test_state_t test_state;


_skcc_arena_t* t_arena(void) {
    return &test_state.arena;
}

void test_failf(const char* file, int line, const char* fmt, ...) {
    test_state.cur_failed = true;
    fprintf(stderr, "  FAILED %s:%d: ", file, line);
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, "\n");
}

void test_run(const char* name, void (*fn)(void)) {
    if (test_state.filter && !strstr(name, test_state.filter)) {
        return;
    }
    test_state.num_run++;
    test_state.cur_failed = false;
    _skcc_arena_init(&test_state.arena, 0);
    fn();
    _skcc_arena_free(&test_state.arena);
    if (test_state.cur_failed) {
        test_state.num_failed++;
        fprintf(stderr, "FAIL %s\n", name);
    }
}

// internal errors in skcc.h: print before abort()
static void test_log(const char* tag, uint32_t log_level, uint32_t log_item_id, const char* message_or_null, uint32_t line_nr, const char* filename_or_null, void* user_data) {
    (void)tag;
    (void)log_item_id;
    (void)user_data;
    if (log_level == 0) {
        fprintf(stderr, "skcc: %s at %s:%d\n", message_or_null ? message_or_null : "panic", filename_or_null ? filename_or_null : "?", (int)line_nr);
        fflush(stderr);
    }
}

void test_skcc_setup(void) {
    skcc_setup(&(skcc_desc_t){ .logger.func = test_log });
}

int main(int argc, char** argv) {
    test_state.filter = (argc > 1) ? argv[1] : 0;
    test_skcc_setup();
    suite_base_base();
    suite_base_arena();
    suite_base_arr();
    suite_base_str();
    suite_base_map();
    suite_base_diag();
    suite_driver_fs();
    suite_base_target();
    suite_front_input();
    suite_front_lex();
    suite_front_pp();
    suite_front_ast();
    suite_front_types();
    suite_front_parse();
    suite_front_builtins();
    suite_front_sema();
    suite_spirv_spv();
    suite_spirv_lower();
    suite_spirv_reflect();
    suite_spirv_slots();
    suite_opt_inline();
    suite_opt_fold();
    suite_opt_dce();
    suite_opt_opt();
    suite_back_textgen();
    suite_back_back();
    suite_back_glsl();
    suite_back_hlsl();
    suite_back_msl();
    suite_back_wgsl();
    suite_back_spirv_vk();
    suite_out_clang();
    suite_out_bare();
    suite_out_common();
    suite_out_zig();
    suite_driver_bytecode();
    suite_out_yaml();
    suite_out_out();
    suite_driver_cli();
    suite_driver_driver();
    suite_skcc_api();
    skcc_shutdown();
    printf("%d tests, %d checks, %d failed\n", test_state.num_run, test_state.num_checks, test_state.num_failed);
    return (test_state.num_failed == 0) ? 0 : 1;
}

// last: includes windows.h on Windows (see app/unity.h)
#include "driver/bytecode.c"
