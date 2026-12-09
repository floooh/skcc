// LLM maintained
#include "driver/cli.h"
#include <stdlib.h>

typedef enum {
    OPT_HELP, OPT_INPUT, OPT_OUTPUT, OPT_SLANG, OPT_FORMAT, OPT_BYTECODE,
    OPT_ERRFMT, OPT_GENVER, OPT_DUMP, OPT_IFDEF, OPT_DEFINES, OPT_MODULE, OPT_REFLECTION,
    OPT_SAVE_SPIRV, OPT_NO_LOG_CMDLINE, OPT_DEP_FILE, OPT_TMPDIR, OPT_NOIFDEF, OPT_X_STOP_AFTER, OPT_X_NO_OPT,
} opt_id_t;

typedef struct {
    opt_id_t id;
    const char* short_name;     // without '-', or NULL
    const char* long_name;      // without '--'
    bool has_value;
    const char* help;
} opt_desc_t;

static const opt_desc_t opt_descs[] = {
    { OPT_HELP, "h", "help", false, "print this help text" },
    { OPT_INPUT, "i", "input", true, "input source file" },
    { OPT_OUTPUT, "o", "output", true, "output file (or file prefix for bare formats)" },
    { OPT_SLANG, "l", "slang", true, "target languages, ':' separated (glsl410:glsl430:glsl300es:glsl310es:hlsl4:hlsl5:metal_macos:metal_ios:metal_sim:wgsl:spirv_vk)" },
    { OPT_FORMAT, "f", "format", true, "output format (default: sokol)" },
    { OPT_BYTECODE, "b", "bytecode", false, "output bytecode (HLSL on Windows, Metal on macOS)" },
    { OPT_ERRFMT, "e", "errfmt", true, "error message format: gcc (default) or msvc" },
    { OPT_GENVER, "g", "genver", true, "version number in the output header comment (default: 1)" },
    { OPT_DUMP, "d", "dump", false, "debug dump to stderr (not implemented)" },
    { OPT_IFDEF, 0, "ifdef", false, "wrap backend code in #if defined(SOKOL_<BACKEND>)" },
    { OPT_DEFINES, 0, "defines", true, "extra preprocessor defines, ':' separated" },
    { OPT_MODULE, "m", "module", true, "override the @module name" },
    { OPT_REFLECTION, "r", "reflection", false, "write reflection functions" },
    { OPT_SAVE_SPIRV, 0, "save-intermediate-spirv", false, "write the intermediate SPIR-V files" },
    { OPT_NO_LOG_CMDLINE, 0, "no-log-cmdline", false, "no command line in the output comment" },
    { OPT_DEP_FILE, 0, "dependency-file", true, "write a make-style dependency file (not implemented)" },
    { OPT_TMPDIR, "t", "tmpdir", true, "directory for temporary files (--bytecode), default: output directory" },
    { OPT_NOIFDEF, "n", "noifdef", false, "obsolete, same as no --ifdef" },
    { OPT_X_STOP_AFTER, 0, "x-stop-after", true, "debug: stop after input|lex|pp|parse|sema|lower|opt|reflect and dump the result" },
    { OPT_X_NO_OPT, 0, "x-no-opt", false, "debug: skip the optimizer" },
};

static const char* format_names[FORMAT_NUM] = {
    "sokol", "sokol_impl", "sokol_decl", "bare", "bare_yaml",
    "sokol_zig", "sokol_odin", "sokol_nim", "sokol_rust", "sokol_d", "sokol_c3", "sokol_c2", "sokol_jai",
};

static const char* stop_names[_SKCC_STOP_NUM] = {
    "none", "input", "lex", "pp", "parse", "sema", "lower", "opt", "reflect",
};

// output formats that the tool writes
static bool format_implemented(format_t f) {
    switch (f) {
        case FORMAT_SOKOL:
        case FORMAT_SOKOL_IMPL:
        case FORMAT_SOKOL_DECL:
        case FORMAT_BARE:
        case FORMAT_BARE_YAML:
        case FORMAT_SOKOL_ZIG:
            return true;
        default:
            return false;
    }
}

const char* format_name(format_t f) {
    SKCC_ASSERT((f >= 0) && (f < FORMAT_NUM));
    return format_names[f];
}

const char* stop_after_name(_skcc_stop_after_t s) {
    SKCC_ASSERT((s >= 0) && (s < _SKCC_STOP_NUM));
    return stop_names[s];
}

static int find_in(const char** names, int num, _skcc_str_t s) {
    for (int i = 0; i < num; i++) {
        if (_skcc_str_eq_cstr(s, names[i])) {
            return i;
        }
    }
    return -1;
}

static void split_colon(_skcc_arena_t* a, _skcc_str_t s, str_arr_t* out) {
    int start = 0;
    for (int i = 0; i <= s.len; i++) {
        if ((i == s.len) || (s.ptr[i] == ':')) {
            if (i > start) {
                _skcc_arr_push(a, out, _skcc_str_sub(s, start, i - start));
            }
            start = i + 1;
        }
    }
}

static bool apply_opt(_skcc_arena_t* a, const opt_desc_t* od, _skcc_str_t val, options_t* o, _skcc_strbuf_t* err) {
    switch (od->id) {
        case OPT_HELP: o->help = true; break;
        case OPT_INPUT: o->input = val; break;
        case OPT_OUTPUT: o->output = val; break;
        case OPT_SLANG: {
            _skcc_slang_list_t list = _skcc_slang_parse_list(val);
            if (!list.ok) {
                _skcc_sb_printf(err, "unknown shader language '%.*s'", _SKCC_STR_ARG(list.bad));
                return false;
            }
            o->slangs = list.mask;
            break;
        }
        case OPT_FORMAT: {
            int f = find_in(format_names, FORMAT_NUM, val);
            if (f < 0) {
                _skcc_sb_printf(err, "unknown output format '%.*s'", _SKCC_STR_ARG(val));
                return false;
            }
            if (!format_implemented((format_t)f)) {
                _skcc_sb_printf(err, "output format '%.*s' is not implemented", _SKCC_STR_ARG(val));
                return false;
            }
            o->format = (format_t)f;
            break;
        }
        case OPT_BYTECODE: o->bytecode = true; break;
        case OPT_ERRFMT:
            if (_skcc_str_eq_cstr(val, "gcc")) {
                o->errfmt = _SKCC_DIAG_FMT_GCC;
            } else if (_skcc_str_eq_cstr(val, "msvc")) {
                o->errfmt = _SKCC_DIAG_FMT_MSVC;
            } else {
                _skcc_sb_printf(err, "unknown error format '%.*s' (must be gcc or msvc)", _SKCC_STR_ARG(val));
                return false;
            }
            break;
        case OPT_GENVER: {
            const char* s = _skcc_str_cstr(a, val);
            char* end = 0;
            long v = strtol(s, &end, 10);
            if ((val.len == 0) || (*end != 0) || (v < 0) || (v > 1000000)) {
                _skcc_sb_printf(err, "invalid --genver value '%.*s'", _SKCC_STR_ARG(val));
                return false;
            }
            o->genver = (int)v;
            break;
        }
        case OPT_DUMP:
        case OPT_DEP_FILE:
            _skcc_sb_printf(err, "option '--%s' is not implemented", od->long_name);
            return false;
        case OPT_IFDEF: o->ifdef = true; break;
        case OPT_DEFINES: split_colon(a, val, &o->defines); break;
        case OPT_MODULE: o->module = val; break;
        case OPT_REFLECTION: o->reflection = true; break;
        case OPT_SAVE_SPIRV: o->save_spirv = true; break;
        case OPT_NO_LOG_CMDLINE: o->no_log_cmdline = true; break;
        case OPT_TMPDIR: o->tmpdir = val; break;
        case OPT_NOIFDEF: o->ifdef = false; break;
        case OPT_X_STOP_AFTER: {
            int s = find_in(stop_names, _SKCC_STOP_NUM, val);
            if (s <= 0) {
                _skcc_sb_printf(err, "unknown phase '%.*s' for --x-stop-after", _SKCC_STR_ARG(val));
                return false;
            }
            o->stop_after = (_skcc_stop_after_t)s;
            break;
        }
        case OPT_X_NO_OPT: o->no_opt = true; break;
        default: SKCC_ASSERT_UNREACHABLE(); break;
    }
    return true;
}

bool cli_parse(_skcc_arena_t* a, int argc, const char* const* argv, options_t* out, _skcc_strbuf_t* err) {
    memset(out, 0, sizeof(*out));
    _skcc_strbuf_t cmd;
    _skcc_sb_init(&cmd, a);
    _skcc_sb_puts(&cmd, "skcc");
    for (int i = 1; i < argc; i++) {
        _skcc_sb_printf(&cmd, " %s", argv[i]);
    }
    out->cmdline = _skcc_sb_str(&cmd);
    out->genver = 1;
    for (int i = 1; i < argc; i++) {
        _skcc_str_t arg = _skcc_str_from_cstr(argv[i]);
        const opt_desc_t* od = 0;
        _skcc_str_t val = _SKCC_STR("");
        bool has_inline_val = false;
        if (_skcc_str_starts_with(arg, _SKCC_STR("--"))) {
            _skcc_str_t name = _skcc_str_sub(arg, 2, arg.len - 2);
            int eq = _skcc_str_find_char(name, '=');
            if (eq >= 0) {
                val = _skcc_str_sub(name, eq + 1, name.len - eq - 1);
                name = _skcc_str_sub(name, 0, eq);
                has_inline_val = true;
            }
            for (int k = 0; k < _SKCC_COUNTOF(opt_descs); k++) {
                if (_skcc_str_eq_cstr(name, opt_descs[k].long_name)) {
                    od = &opt_descs[k];
                    break;
                }
            }
        } else if ((arg.len >= 2) && (arg.ptr[0] == '-')) {
            _skcc_str_t name = _skcc_str_sub(arg, 1, 1);
            for (int k = 0; k < _SKCC_COUNTOF(opt_descs); k++) {
                if (opt_descs[k].short_name && _skcc_str_eq_cstr(name, opt_descs[k].short_name)) {
                    od = &opt_descs[k];
                    break;
                }
            }
            if (od && (arg.len > 2)) {
                // '-ifile' or '-i=file'
                val = _skcc_str_sub(arg, 2, arg.len - 2);
                if (val.ptr[0] == '=') {
                    val = _skcc_str_sub(val, 1, val.len - 1);
                }
                has_inline_val = true;
            }
        } else {
            _skcc_sb_printf(err, "unexpected argument '%s'", argv[i]);
            return false;
        }
        if (!od) {
            _skcc_sb_printf(err, "unknown option '%s'", argv[i]);
            return false;
        }
        if (od->has_value && !has_inline_val) {
            if ((i + 1) >= argc) {
                _skcc_sb_printf(err, "option '%s' needs a value", argv[i]);
                return false;
            }
            val = _skcc_str_from_cstr(argv[++i]);
        } else if (!od->has_value && has_inline_val) {
            _skcc_sb_printf(err, "option '%s' takes no value", argv[i]);
            return false;
        }
        if (!apply_opt(a, od, val, out, err)) {
            return false;
        }
    }
    if (out->help) {
        return true;
    }
    // as sokol-shdc: one HLSL and one desktop GLSL version at most
    const uint32_t hlsl = out->slangs & (_SKCC_SLANG_BIT(_SKCC_SLANG_HLSL4) | _SKCC_SLANG_BIT(_SKCC_SLANG_HLSL5));
    const uint32_t glsl = out->slangs & (_SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410) | _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL430));
    if (hlsl & (hlsl - 1)) {
        _skcc_sb_puts(err, "only one of hlsl4 or hlsl5 output can be selected");
        return false;
    }
    if (glsl & (glsl - 1)) {
        _skcc_sb_puts(err, "only one of glsl410 or glsl430 output can be selected");
        return false;
    }
    if (out->input.len == 0) {
        _skcc_sb_puts(err, "no input file (-i)");
        return false;
    }
    if (out->stop_after == _SKCC_STOP_NONE) {
        if (out->output.len == 0) {
            _skcc_sb_puts(err, "no output file (-o)");
            return false;
        }
        if (out->slangs == 0) {
            _skcc_sb_puts(err, "no shader language (-l)");
            return false;
        }
    } else if (out->slangs == 0) {
        out->slangs = _SKCC_SLANG_BIT(_SKCC_SLANG_GLSL410);
    }
    return true;
}

void cli_help(_skcc_strbuf_t* sb) {
    _skcc_sb_puts(sb, "skcc: shader cross-compiler for sokol_gfx.h\n\n");
    _skcc_sb_puts(sb, "usage: skcc -i <input.glsl> -o <output> -l <slang>[:<slang>...] [options]\n\n");
    for (int i = 0; i < _SKCC_COUNTOF(opt_descs); i++) {
        const opt_desc_t* od = &opt_descs[i];
        if (od->short_name) {
            _skcc_sb_printf(sb, "  -%s, --%s%s\n", od->short_name, od->long_name, od->has_value ? " <value>" : "");
        } else {
            _skcc_sb_printf(sb, "  --%s%s\n", od->long_name, od->has_value ? " <value>" : "");
        }
        _skcc_sb_printf(sb, "      %s\n", od->help);
    }
    _skcc_sb_puts(sb, "\noutput formats:");
    for (int i = 0; i < FORMAT_NUM; i++) {
        if (format_implemented((format_t)i)) {
            _skcc_sb_printf(sb, " %s", format_names[i]);
        }
    }
    _skcc_sb_puts(sb, "\n");
}
