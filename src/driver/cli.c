// LLM maintained
#include "driver/cli.h"
#include <stdlib.h>

typedef enum {
    OPT_HELP, OPT_VERSION, OPT_INPUT, OPT_OUTPUT, OPT_SLANG, OPT_FORMAT, OPT_BYTECODE,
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
    { OPT_VERSION, 0, "version", false, "print the version" },
    { OPT_INPUT, "i", "input", true, "input source file" },
    { OPT_OUTPUT, "o", "output", true, "output file (or file prefix for bare formats)" },
    { OPT_SLANG, "l", "slang", true, "target languages, ':' separated (glsl410:glsl430:glsl300es:glsl310es:hlsl4:hlsl5:metal_macos:metal_ios:metal_sim:wgsl:spirv_vk)" },
    { OPT_FORMAT, "f", "format", true, "output format (default: sokol)" },
    { OPT_BYTECODE, "b", "bytecode", false, "output bytecode (HLSL on Windows, Metal on macOS)" },
    { OPT_ERRFMT, "e", "errfmt", true, "error message format: gcc (default) or msvc" },
    { OPT_GENVER, "g", "genver", true, "version number in the output header comment (default: 1)" },
    { OPT_DUMP, "d", "dump", false, "debug dump to stderr" },
    { OPT_IFDEF, 0, "ifdef", false, "wrap backend code in #if defined(SOKOL_<BACKEND>)" },
    { OPT_DEFINES, 0, "defines", true, "extra preprocessor defines, ':' separated" },
    { OPT_MODULE, "m", "module", true, "override the @module name" },
    { OPT_REFLECTION, "r", "reflection", false, "write reflection functions" },
    { OPT_SAVE_SPIRV, 0, "save-intermediate-spirv", false, "write the intermediate SPIR-V files" },
    { OPT_NO_LOG_CMDLINE, 0, "no-log-cmdline", false, "no command line in the output comment" },
    { OPT_DEP_FILE, 0, "dependency-file", true, "write a make-style dependency file" },
    { OPT_TMPDIR, "t", "tmpdir", true, "directory for temporary files (--bytecode), default: output directory" },
    { OPT_NOIFDEF, "n", "noifdef", false, "obsolete, same as no --ifdef" },
    { OPT_X_STOP_AFTER, 0, "x-stop-after", true, "debug: stop after input|lex|pp|parse|sema|lower|opt|reflect and dump the result" },
    { OPT_X_NO_OPT, 0, "x-no-opt", false, "debug: skip the optimizer" },
};

static const char* format_names[FORMAT_NUM] = {
    "sokol", "sokol_impl", "sokol_decl", "bare", "bare_yaml",
    "sokol_zig", "sokol_odin", "sokol_nim", "sokol_rust", "sokol_d", "sokol_c3", "sokol_c2", "sokol_jai",
};

static const char* stop_names[STOP_NUM] = {
    "none", "input", "lex", "pp", "parse", "sema", "lower", "opt", "reflect",
};

const char* format_name(format_t f) {
    SKCC_ASSERT((f >= 0) && (f < FORMAT_NUM));
    return format_names[f];
}

const char* stop_after_name(stop_after_t s) {
    SKCC_ASSERT((s >= 0) && (s < STOP_NUM));
    return stop_names[s];
}

static int find_in(const char** names, int num, str_t s) {
    for (int i = 0; i < num; i++) {
        if (str_eq_cstr(s, names[i])) {
            return i;
        }
    }
    return -1;
}

static void split_colon(arena_t* a, str_t s, str_arr_t* out) {
    int start = 0;
    for (int i = 0; i <= s.len; i++) {
        if ((i == s.len) || (s.ptr[i] == ':')) {
            if (i > start) {
                arr_push(a, out, str_sub(s, start, i - start));
            }
            start = i + 1;
        }
    }
}

static bool apply_opt(arena_t* a, const opt_desc_t* od, str_t val, options_t* o, strbuf_t* err) {
    switch (od->id) {
        case OPT_HELP: o->help = true; break;
        case OPT_VERSION: o->version = true; break;
        case OPT_INPUT: o->input = val; break;
        case OPT_OUTPUT: o->output = val; break;
        case OPT_SLANG: {
            str_t bad;
            if (!slang_parse_list(val, &o->slangs, &bad)) {
                sb_printf(err, "unknown shader language '%.*s'", STR_ARG(bad));
                return false;
            }
            break;
        }
        case OPT_FORMAT: {
            int f = find_in(format_names, FORMAT_NUM, val);
            if (f < 0) {
                sb_printf(err, "unknown output format '%.*s'", STR_ARG(val));
                return false;
            }
            o->format = (format_t)f;
            break;
        }
        case OPT_BYTECODE: o->bytecode = true; break;
        case OPT_ERRFMT:
            if (str_eq_cstr(val, "gcc")) {
                o->errfmt = DIAG_FMT_GCC;
            } else if (str_eq_cstr(val, "msvc")) {
                o->errfmt = DIAG_FMT_MSVC;
            } else {
                sb_printf(err, "unknown error format '%.*s' (must be gcc or msvc)", STR_ARG(val));
                return false;
            }
            break;
        case OPT_GENVER: {
            const char* s = str_cstr(a, val);
            char* end = 0;
            long v = strtol(s, &end, 10);
            if ((val.len == 0) || (*end != 0) || (v < 0) || (v > 1000000)) {
                sb_printf(err, "invalid --genver value '%.*s'", STR_ARG(val));
                return false;
            }
            o->genver = (int)v;
            break;
        }
        case OPT_DUMP: o->dump = true; break;
        case OPT_IFDEF: o->ifdef = true; break;
        case OPT_DEFINES: split_colon(a, val, &o->defines); break;
        case OPT_MODULE: o->module = val; break;
        case OPT_REFLECTION: o->reflection = true; break;
        case OPT_SAVE_SPIRV: o->save_spirv = true; break;
        case OPT_NO_LOG_CMDLINE: o->no_log_cmdline = true; break;
        case OPT_DEP_FILE: o->dep_file = val; break;
        case OPT_TMPDIR: o->tmpdir = val; break;
        case OPT_NOIFDEF: o->ifdef = false; break;
        case OPT_X_STOP_AFTER: {
            int s = find_in(stop_names, STOP_NUM, val);
            if (s <= 0) {
                sb_printf(err, "unknown phase '%.*s' for --x-stop-after", STR_ARG(val));
                return false;
            }
            o->stop_after = (stop_after_t)s;
            break;
        }
        case OPT_X_NO_OPT: o->no_opt = true; break;
        default: SKCC_ASSERT_UNREACHABLE(); break;
    }
    return true;
}

bool cli_parse(arena_t* a, int argc, const char* const* argv, options_t* out, strbuf_t* err) {
    memset(out, 0, sizeof(*out));
    strbuf_t cmd;
    sb_init(&cmd, a);
    sb_puts(&cmd, "skcc");
    for (int i = 1; i < argc; i++) {
        sb_printf(&cmd, " %s", argv[i]);
    }
    out->cmdline = sb_str(&cmd);
    out->genver = 1;
    for (int i = 1; i < argc; i++) {
        str_t arg = str_from_cstr(argv[i]);
        const opt_desc_t* od = 0;
        str_t val = STR("");
        bool has_inline_val = false;
        if (str_starts_with(arg, STR("--"))) {
            str_t name = str_sub(arg, 2, arg.len - 2);
            int eq = str_find_char(name, '=');
            if (eq >= 0) {
                val = str_sub(name, eq + 1, name.len - eq - 1);
                name = str_sub(name, 0, eq);
                has_inline_val = true;
            }
            for (int k = 0; k < SKCC_COUNTOF(opt_descs); k++) {
                if (str_eq_cstr(name, opt_descs[k].long_name)) {
                    od = &opt_descs[k];
                    break;
                }
            }
        } else if ((arg.len >= 2) && (arg.ptr[0] == '-')) {
            str_t name = str_sub(arg, 1, 1);
            for (int k = 0; k < SKCC_COUNTOF(opt_descs); k++) {
                if (opt_descs[k].short_name && str_eq_cstr(name, opt_descs[k].short_name)) {
                    od = &opt_descs[k];
                    break;
                }
            }
            if (od && (arg.len > 2)) {
                // '-ifile' or '-i=file'
                val = str_sub(arg, 2, arg.len - 2);
                if (val.ptr[0] == '=') {
                    val = str_sub(val, 1, val.len - 1);
                }
                has_inline_val = true;
            }
        } else {
            sb_printf(err, "unexpected argument '%s'", argv[i]);
            return false;
        }
        if (!od) {
            sb_printf(err, "unknown option '%s'", argv[i]);
            return false;
        }
        if (od->has_value && !has_inline_val) {
            if ((i + 1) >= argc) {
                sb_printf(err, "option '%s' needs a value", argv[i]);
                return false;
            }
            val = str_from_cstr(argv[++i]);
        } else if (!od->has_value && has_inline_val) {
            sb_printf(err, "option '%s' takes no value", argv[i]);
            return false;
        }
        if (!apply_opt(a, od, val, out, err)) {
            return false;
        }
    }
    if (out->help || out->version) {
        return true;
    }
    // as sokol-shdc: one HLSL and one desktop GLSL version at most
    const uint32_t hlsl = out->slangs & (SLANG_BIT(SLANG_HLSL4) | SLANG_BIT(SLANG_HLSL5));
    const uint32_t glsl = out->slangs & (SLANG_BIT(SLANG_GLSL410) | SLANG_BIT(SLANG_GLSL430));
    if (hlsl & (hlsl - 1)) {
        sb_puts(err, "only one of hlsl4 or hlsl5 output can be selected");
        return false;
    }
    if (glsl & (glsl - 1)) {
        sb_puts(err, "only one of glsl410 or glsl430 output can be selected");
        return false;
    }
    if (out->input.len == 0) {
        sb_puts(err, "no input file (-i)");
        return false;
    }
    if (out->stop_after == STOP_NONE) {
        if (out->output.len == 0) {
            sb_puts(err, "no output file (-o)");
            return false;
        }
        if (out->slangs == 0) {
            sb_puts(err, "no shader language (-l)");
            return false;
        }
    } else if (out->slangs == 0) {
        out->slangs = SLANG_BIT(SLANG_GLSL410);
    }
    return true;
}

void cli_help(strbuf_t* sb) {
    sb_puts(sb, "skcc " SKCC_VERSION ": shader cross-compiler for sokol_gfx.h\n\n");
    sb_puts(sb, "usage: skcc -i <input.glsl> -o <output> -l <slang>[:<slang>...] [options]\n\n");
    for (int i = 0; i < SKCC_COUNTOF(opt_descs); i++) {
        const opt_desc_t* od = &opt_descs[i];
        if (od->short_name) {
            sb_printf(sb, "  -%s, --%s%s\n", od->short_name, od->long_name, od->has_value ? " <value>" : "");
        } else {
            sb_printf(sb, "  --%s%s\n", od->long_name, od->has_value ? " <value>" : "");
        }
        sb_printf(sb, "      %s\n", od->help);
    }
    sb_puts(sb, "\noutput formats:");
    for (int i = 0; i < FORMAT_NUM; i++) {
        sb_printf(sb, " %s", format_names[i]);
    }
    sb_puts(sb, "\n");
}
