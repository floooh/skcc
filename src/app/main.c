// LLM maintained
// skcc command line entry point.
#include "app/unity.h"
#include <stdio.h>
#include <stdlib.h>

// out of memory: message and the internal error exit code
static void* tool_alloc(size_t size, void* user_data) {
    (void)user_data;
    void* ptr = malloc(size);
    if (!ptr) {
        fprintf(stderr, "skcc: fatal: out of memory\n");
        exit(SKCC_EXIT_INTERNAL_ERROR);
    }
    return ptr;
}

static void tool_free(void* ptr, void* user_data) {
    (void)user_data;
    free(ptr);
}

// internal errors (the driver prints the compile messages itself): message
// and the internal error exit code (skcc.h would call abort())
static void tool_log(const char* tag, uint32_t log_level, uint32_t log_item_id, const char* message_or_null, uint32_t line_nr, const char* filename_or_null, void* user_data) {
    (void)tag;
    (void)log_item_id;
    (void)user_data;
    if (log_level == 0) {
        fprintf(stderr, "skcc: %s at %s:%d\n", message_or_null ? message_or_null : "panic", filename_or_null ? filename_or_null : "?", (int)line_nr);
        exit(SKCC_EXIT_INTERNAL_ERROR);
    }
}

int main(int argc, char** argv) {
    skcc_setup(&(skcc_desc_t){
        .allocator = { .alloc_fn = tool_alloc, .free_fn = tool_free },
        .logger = { .func = tool_log },
    });
    _skcc_arena_t arena;
    _skcc_arena_init(&arena, 0);
    options_t opts;
    _skcc_strbuf_t msg;
    _skcc_sb_init(&msg, &arena);
    int code = SKCC_EXIT_OK;
    if (!cli_parse(&arena, argc, (const char**)argv, &opts, &msg)) {
        fprintf(stderr, "skcc: %s (use --help)\n", msg.buf);
        code = SKCC_EXIT_USER_ERROR;
    } else if (opts.help) {
        cli_help(&msg);
        fputs(msg.buf, stdout);
    } else {
        code = driver_run(&opts);
    }
    _skcc_arena_free(&arena);
    skcc_shutdown();
    return code;
}

// last: includes windows.h on Windows (see app/unity.h)
#include "driver/bytecode.c"
