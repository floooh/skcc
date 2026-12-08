// LLM maintained
// skcc-test: runs all test suites. Usage: skcc-test [name-filter]
#include "test.h"
#include <stdarg.h>

test_state_t test_state;

void suite_base_arena(void);
void suite_base_arr(void);
void suite_base_str(void);
void suite_base_diag(void);
void suite_base_fs(void);
void suite_base_target(void);
void suite_front_input(void);
void suite_front_lex(void);
void suite_front_pp(void);
void suite_front_ast(void);
void suite_front_types(void);
void suite_front_builtins(void);
void suite_front_sema(void);
void suite_front_parse(void);
void suite_spirv_spv(void);
void suite_spirv_lower(void);
void suite_spirv_reflect(void);
void suite_spirv_slots(void);
void suite_opt_inline(void);
void suite_opt_fold(void);
void suite_opt_dce(void);
void suite_opt_opt(void);
void suite_back_textgen(void);
void suite_back_back(void);
void suite_back_glsl(void);
void suite_back_hlsl(void);
void suite_back_msl(void);
void suite_back_wgsl(void);
void suite_back_spirv_vk(void);
void suite_out_clang(void);
void suite_out_bare(void);
void suite_out_common(void);
void suite_out_zig(void);
void suite_back_bytecode(void);
void suite_out_yaml(void);
void suite_out_out(void);
void suite_driver_cli(void);

arena_t* t_arena(void) {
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
    arena_init(&test_state.arena, 0);
    fn();
    arena_free(&test_state.arena);
    if (test_state.cur_failed) {
        test_state.num_failed++;
        fprintf(stderr, "FAIL %s\n", name);
    }
}

int main(int argc, char** argv) {
    test_state.filter = (argc > 1) ? argv[1] : 0;
    suite_base_arena();
    suite_base_arr();
    suite_base_str();
    suite_base_diag();
    suite_base_fs();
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
    suite_back_bytecode();
    suite_out_yaml();
    suite_out_out();
    suite_driver_cli();
    printf("%d tests, %d checks, %d failed\n", test_state.num_run, test_state.num_checks, test_state.num_failed);
    return (test_state.num_failed == 0) ? 0 : 1;
}
