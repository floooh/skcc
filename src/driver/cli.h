// LLM maintained
// cli: command line parsing (sokol-shdc compatible), see doc/spec/09-cli.md.
#pragma once

// exit codes
#define SKCC_EXIT_OK (0)
#define SKCC_EXIT_USER_ERROR (10)
#define SKCC_EXIT_INTERNAL_ERROR (20)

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

typedef _SKCC_ARR(_skcc_str_t) str_arr_t;

typedef struct {
    bool help;
    bool version;
    _skcc_str_t input;
    _skcc_str_t output;
    uint32_t slangs;            // _SKCC_SLANG_BIT() mask
    format_t format;
    _skcc_diag_fmt_t errfmt;
    bool bytecode;
    _skcc_str_t tmpdir;               // --tmpdir, for the bytecode tools
    int genver;
    bool dump;
    bool ifdef;
    str_arr_t defines;
    _skcc_str_t module;
    bool reflection;
    bool save_spirv;
    bool no_log_cmdline;
    _skcc_str_t dep_file;
    _skcc_stop_after_t stop_after;
    bool no_opt;
    _skcc_str_t cmdline;              // for the output header comment
} options_t;

// returns false on error, message in err
bool cli_parse(_skcc_arena_t* a, int argc, const char* const* argv, options_t* out, _skcc_strbuf_t* err);
void cli_help(_skcc_strbuf_t* sb);
const char* format_name(format_t f);
const char* stop_after_name(_skcc_stop_after_t s);
