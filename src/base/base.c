// LLM maintained
#include "base/base.h"
#include <stdio.h>
#include <stdlib.h>

void skcc_assert_failed(const char* cond, const char* file, int line) {
    fprintf(stderr, "skcc: internal error: assert '%s' failed at %s:%d\n", cond, file, line);
    fflush(stderr);
    abort();
}

void skcc_fatal(const char* msg) {
    fprintf(stderr, "skcc: fatal: %s\n", msg);
    fflush(stderr);
    exit(SKCC_EXIT_INTERNAL_ERROR);
}
