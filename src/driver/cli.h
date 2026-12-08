// LLM maintained
// cli: command line parsing (sokol-shdc compatible), see .claude/spec/09-cli.md.
#pragma once
#include "base/diag.h"
#include "base/target.h"

typedef enum {
    FORMAT_SOKOL,
    FORMAT_SOKOL_IMPL,
    FORMAT_SOKOL_DECL,
    FORMAT_BARE,
    FORMAT_BARE_YAML,
    FORMAT_SOKOL_ZIG,
    FORMAT_SOKOL_ODIN,
    FORMAT_SOKOL_NIM,
    FORMAT_SOKOL_RUST,
    FORMAT_SOKOL_D,
    FORMAT_SOKOL_C3,
    FORMAT_SOKOL_C2,
    FORMAT_SOKOL_JAI,
    FORMAT_NUM,
} format_t;

// pipeline phase to stop after (--x-stop-after)
typedef enum {
    STOP_NONE,
    STOP_INPUT,
    STOP_LEX,
    STOP_PP,
    STOP_PARSE,
    STOP_SEMA,
    STOP_LOWER,
    STOP_OPT,
    STOP_REFLECT,
    STOP_NUM,
} stop_after_t;

typedef ARR(str_t) str_arr_t;

typedef struct {
    bool help;
    bool version;
    str_t input;
    str_t output;
    uint32_t slangs;            // SLANG_BIT() mask
    format_t format;
    diag_fmt_t errfmt;
    bool bytecode;
    str_t tmpdir;               // --tmpdir, for the bytecode tools
    int genver;
    bool dump;
    bool ifdef;
    str_arr_t defines;
    str_t module;
    bool reflection;
    bool save_spirv;
    bool no_log_cmdline;
    str_t dep_file;
    stop_after_t stop_after;
    bool no_opt;
    str_t cmdline;              // for the output header comment
} options_t;

// returns false on error, message in err
bool cli_parse(arena_t* a, int argc, const char* const* argv, options_t* out, strbuf_t* err);
void cli_help(strbuf_t* sb);
const char* format_name(format_t f);
const char* stop_after_name(stop_after_t s);
