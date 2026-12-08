// LLM maintained
// skcc command line entry point.
#include "driver/driver.h"
#include <stdio.h>

int main(int argc, char** argv) {
    arena_t arena;
    arena_init(&arena, 0);
    options_t opts;
    strbuf_t msg;
    sb_init(&msg, &arena);
    int code = SKCC_EXIT_OK;
    if (!cli_parse(&arena, argc, (const char**)argv, &opts, &msg)) {
        fprintf(stderr, "skcc: %s (use --help)\n", msg.buf);
        code = SKCC_EXIT_USER_ERROR;
    } else if (opts.help) {
        cli_help(&msg);
        fputs(msg.buf, stdout);
    } else if (opts.version) {
        puts("skcc " SKCC_VERSION);
    } else {
        code = driver_run(&opts);
    }
    arena_free(&arena);
    return code;
}
