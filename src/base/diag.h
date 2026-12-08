// LLM maintained
// diag: source locations and diagnostic messages.
#pragma once
#include "base/str.h"
#include "base/arr.h"

// file index 0 is the synthetic file "<skcc>" (prefix lines, built-ins)
#define DIAG_FILE_SKCC (0)
#define DIAG_MAX_ERRORS (50)

typedef struct {
    int file;   // index into diag_t.files
    int line;   // 1-based, 0 = unknown
    int col;    // 1-based, 0 = unknown
} src_loc_t;

typedef enum {
    DIAG_ERROR,
    DIAG_WARNING,
} diag_kind_t;

typedef enum {
    DIAG_FMT_GCC,
    DIAG_FMT_MSVC,
} diag_fmt_t;

typedef struct {
    diag_kind_t kind;
    src_loc_t loc;
    str_t msg;
} diag_msg_t;

typedef struct {
    arena_t* arena;
    diag_fmt_t fmt;
    ARR(str_t) files;
    ARR(diag_msg_t) msgs;
    int num_errors;
} diag_t;

void diag_init(diag_t* d, arena_t* a);
// register a file path, returns its index (same path returns same index)
int diag_add_file(diag_t* d, str_t path);
str_t diag_file_path(const diag_t* d, int file);
void diag_error(diag_t* d, src_loc_t loc, const char* fmt, ...);
void diag_warning(diag_t* d, src_loc_t loc, const char* fmt, ...);
bool diag_has_errors(const diag_t* d);
// format one message in the selected format (no newline)
str_t diag_format(const diag_t* d, const diag_msg_t* m, arena_t* a);
// write all messages to a FILE* (stdio), one per line
void diag_print(const diag_t* d, void* file);
