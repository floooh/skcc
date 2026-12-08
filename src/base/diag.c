// LLM maintained
#include "base/diag.h"
#include <stdio.h>

void diag_init(diag_t* d, arena_t* a) {
    memset(d, 0, sizeof(*d));
    d->arena = a;
    d->fmt = DIAG_FMT_GCC;
    diag_add_file(d, STR("<skcc>"));
}

int diag_add_file(diag_t* d, str_t path) {
    for (int i = 0; i < d->files.len; i++) {
        if (str_eq(d->files.items[i], path)) {
            return i;
        }
    }
    arr_push(d->arena, &d->files, str_dup(d->arena, path));
    return d->files.len - 1;
}

str_t diag_file_path(const diag_t* d, int file) {
    SKCC_ASSERT((file >= 0) && (file < d->files.len));
    return d->files.items[file];
}

static void add_msg(diag_t* d, diag_kind_t kind, src_loc_t loc, const char* fmt, va_list args) {
    if (kind == DIAG_ERROR) {
        d->num_errors++;
        if (d->num_errors > DIAG_MAX_ERRORS) {
            return;
        }
    }
    diag_msg_t m = { kind, loc, str_vfmt(d->arena, fmt, args) };
    arr_push(d->arena, &d->msgs, m);
}

void diag_error(diag_t* d, src_loc_t loc, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    add_msg(d, DIAG_ERROR, loc, fmt, args);
    va_end(args);
}

void diag_warning(diag_t* d, src_loc_t loc, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    add_msg(d, DIAG_WARNING, loc, fmt, args);
    va_end(args);
}

bool diag_has_errors(const diag_t* d) {
    return d->num_errors > 0;
}

str_t diag_format(const diag_t* d, const diag_msg_t* m, arena_t* a) {
    str_t path = diag_file_path(d, m->loc.file);
    const char* kind = (m->kind == DIAG_ERROR) ? "error" : "warning";
    if (d->fmt == DIAG_FMT_MSVC) {
        return str_fmt(a, "%.*s(%d): %s: %.*s", STR_ARG(path), m->loc.line, kind, STR_ARG(m->msg));
    } else {
        return str_fmt(a, "%.*s:%d:%d: %s: %.*s", STR_ARG(path), m->loc.line, m->loc.col, kind, STR_ARG(m->msg));
    }
}

void diag_print(const diag_t* d, void* file) {
    FILE* fp = (FILE*)file;
    arena_t tmp;
    arena_init(&tmp, 64 * 1024);
    for (int i = 0; i < d->msgs.len; i++) {
        str_t s = diag_format(d, &d->msgs.items[i], &tmp);
        fprintf(fp, "%.*s\n", STR_ARG(s));
    }
    if (d->num_errors > DIAG_MAX_ERRORS) {
        fprintf(fp, "skcc: too many errors (%d), only the first %d are shown\n", d->num_errors, DIAG_MAX_ERRORS);
    }
    arena_free(&tmp);
}
