// LLM maintained
// back_bytecode (--bytecode): HLSL and Metal bytecode with the platform tools,
// as sokol-shdc: D3DCompile from d3dcompiler_47.dll on Windows, xcrun metal
// and metallib on macOS. On other hosts there is no bytecode.
#if defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L     // popen
#endif
#include "back/bytecode.h"
#include "front/builtins.h"
#include "base/fs.h"
#include <stdio.h>
#include <string.h>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4115)  // named type definition in parentheses (SDK header)
#endif
#include <d3dcompiler.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif

#if defined(__APPLE__) || defined(_WIN32)
// next line of a tool output, false at the end
static bool next_line(str_t* rest, str_t* line) {
    if (rest->len == 0) {
        return false;
    }
    int n = str_find_char(*rest, '\n');
    n = (n < 0) ? rest->len : n;
    *line = str_sub(*rest, 0, n);
    *rest = (n < rest->len) ? str_sub(*rest, n + 1, rest->len - n - 1) : str_sub(*rest, n, 0);
    return true;
}

// "<file>:<line>:<col>: error: <msg>" (Metal) or "<file>(<line>,<col>): error X0000: <msg>" (HLSL):
// the message after "error: ", or an empty string for other lines
static str_t error_msg(str_t line) {
    static const char key[] = ": error";
    for (int i = 1; i + (int)sizeof(key) - 1 <= line.len; i++) {
        if ((memcmp(line.ptr + i, key, sizeof(key) - 1) == 0) && ((line.ptr[i - 1] >= '0' && line.ptr[i - 1] <= '9') || (line.ptr[i - 1] == ')'))) {
            int k = i + (int)sizeof(key) - 1;
            while ((k < line.len) && (line.ptr[k] != ':')) {
                k++;
            }
            k = (k < line.len) ? k + 1 : k;
            return str_trim(str_sub(line, k, line.len - k));
        }
    }
    return STR("");
}

// reports the compiler errors of a tool output, returns the number of errors
static int report_errors(diag_t* d, src_loc_t loc, const char* tool, str_t output) {
    int n = 0;
    str_t rest = output;
    str_t line;
    while (next_line(&rest, &line)) {
        str_t msg = error_msg(line);
        if (msg.len > 0) {
            diag_error(d, loc, "%s: %.*s", tool, STR_ARG(msg));
            n++;
        }
    }
    return n;
}
#endif

#if defined(__APPLE__)
// path in single quotes for the shell
static str_t shell_quote(arena_t* a, str_t s) {
    strbuf_t sb;
    sb_init(&sb, a);
    sb_putc(&sb, '\'');
    for (int i = 0; i < s.len; i++) {
        if (s.ptr[i] == '\'') {
            sb_puts(&sb, "'\\''");
        } else {
            sb_putc(&sb, s.ptr[i]);
        }
    }
    sb_putc(&sb, '\'');
    return sb_str(&sb);
}

// runs a command, output: stdout and stderr; returns the exit code
static int run(arena_t* a, str_t cmd, str_t* output) {
    strbuf_t sb;
    sb_init(&sb, a);
    int code = -1;
    FILE* p = popen(str_cstr(a, str_fmt(a, "%.*s 2>&1", STR_ARG(cmd))), "r");
    if (p) {
        char buf[1024];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), p)) > 0) {
            for (size_t i = 0; i < n; i++) {
                sb_putc(&sb, buf[i]);
            }
        }
        code = pclose(p);
    }
    *output = sb_str(&sb);
    return code;
}

typedef enum {
    MTL_OK,
    MTL_ERROR,          // compile error (reported)
    MTL_NO_TOOL,        // the tool does not run (warning reported, source code)
} mtl_result_t;

// a failed tool: the compiler errors, or a warning and source code when the tool does not run
static mtl_result_t tool_failed(diag_t* d, src_loc_t loc, const char* tool, str_t output) {
    if (report_errors(d, loc, tool, output) > 0) {
        return MTL_ERROR;
    }
    str_t rest = output;
    str_t first = STR("");
    next_line(&rest, &first);
    diag_warning(d, loc, "failed to run Metal tool '%s', writing source code (%.*s)", tool, STR_ARG(first));
    return MTL_NO_TOOL;
}

static mtl_result_t metal_compile(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, slang_t sl, str_t src, str_t base) {
    const bool macos = (sl == SLANG_METAL_MACOS);
    const char* sdk = macos ? "macosx" : "iphoneos";
    const char* std = macos ? "-mmacosx-version-min=10.11 -std=macos-metal1.2" : "-miphoneos-version-min=9.0 -std=ios-metal2.0";
    str_t src_path = str_fmt(a, "%.*s.metal", STR_ARG(base));
    str_t air_path = str_fmt(a, "%.*s.air", STR_ARG(base));
    str_t lib_path = str_fmt(a, "%.*s.metallib", STR_ARG(base));
    if (!fs_write_file(src_path, src.ptr, (size_t)src.len)) {
        diag_error(d, loc, "can't write file '%.*s'", STR_ARG(src_path));
        return MTL_ERROR;
    }
    str_t output;
    mtl_result_t res = MTL_OK;
    str_t cc = str_fmt(a, "xcrun --sdk %s metal -arch air64 -emit-llvm -ffast-math -c %s -o %.*s %.*s", sdk, std,
        STR_ARG(shell_quote(a, air_path)), STR_ARG(shell_quote(a, src_path)));
    if (run(a, cc, &output) != 0) {
        res = tool_failed(d, loc, "metal", output);
    } else {
        str_t link = str_fmt(a, "xcrun --sdk %s metallib -o %.*s %.*s", sdk, STR_ARG(shell_quote(a, lib_path)), STR_ARG(shell_quote(a, air_path)));
        if (run(a, link, &output) != 0) {
            res = tool_failed(d, loc, "metallib", output);
        } else if (!fs_read_file(a, lib_path, out)) {
            diag_warning(d, loc, "can't read Metal bytecode file '%.*s', writing source code", STR_ARG(lib_path));
            *out = STR("");
        }
    }
    remove(str_cstr(a, src_path));
    remove(str_cstr(a, air_path));
    remove(str_cstr(a, lib_path));
    return res;
}
#endif

#if defined(_WIN32)
static stage_t snippet_stage(snippet_kind_t k) {
    return (k == SNIPPET_VS) ? STAGE_VS : (k == SNIPPET_FS) ? STAGE_FS : STAGE_CS;
}

// as out_hlsl_target()
static const char* d3d_target(slang_t sl, stage_t st) {
    static const char* t4[STAGE_NUM] = { "vs_4_0", "ps_4_0", "cs_4_0" };
    static const char* t5[STAGE_NUM] = { "vs_5_0", "ps_5_0", "cs_5_0" };
    return (sl == SLANG_HLSL4) ? t4[st] : t5[st];
}

static pD3DCompile d3d_compile_func;

static bool load_d3dcompiler(void) {
    static HMODULE dll;
    if (!dll) {
        dll = LoadLibraryA("d3dcompiler_47.dll");
        if (dll) {
            d3d_compile_func = (pD3DCompile)(void*)GetProcAddress(dll, "D3DCompile");
        }
    }
    return d3d_compile_func != 0;
}

static bool d3d_compile(str_t* out, arena_t* a, diag_t* d, src_loc_t loc, slang_t sl, stage_t st, str_t src) {
    ID3DBlob* code = 0;
    ID3DBlob* errors = 0;
    HRESULT hr = d3d_compile_func(src.ptr, (SIZE_T)src.len, 0, 0, 0, "main", d3d_target(sl, st),
        D3DCOMPILE_PACK_MATRIX_COLUMN_MAJOR | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    bool ok = true;
    if (FAILED(hr)) {
        str_t text = STR("");
        if (errors) {
            // the error text ends with a 0
            const char* ptr = (const char*)ID3D10Blob_GetBufferPointer(errors);
            int len = (int)ID3D10Blob_GetBufferSize(errors);
            while ((len > 0) && (ptr[len - 1] == 0)) {
                len--;
            }
            text = str_dup(a, (str_t){ ptr, len });
        }
        if (report_errors(d, loc, "D3DCompile", text) == 0) {
            diag_error(d, loc, "D3DCompile failed (HRESULT 0x%08lx): %.*s", (unsigned long)hr, STR_ARG(str_trim(text)));
        }
        ok = false;
    } else if (code) {
        *out = str_dup(a, (str_t){ (const char*)ID3D10Blob_GetBufferPointer(code), (int)ID3D10Blob_GetBufferSize(code) });
    }
    if (code) {
        ID3D10Blob_Release(code);
    }
    if (errors) {
        ID3D10Blob_Release(errors);
    }
    return ok;
}
#endif

bool back_bytecode(str_t* out, arena_t* a, diag_t* d, const input_t* inp, uint32_t slangs, const str_t* sources, str_t output_path, str_t tmp_dir) {
    const int n = inp->snippets.len;
    memset(out, 0, sizeof(str_t) * (size_t)SLANG_NUM * (size_t)SKCC_MAX(n, 1));
    bool ok = true;
#if defined(__APPLE__) || defined(_WIN32)
    str_t name = output_path;
    for (int i = name.len - 1; i >= 0; i--) {
        if ((name.ptr[i] == '/') || (name.ptr[i] == '\\')) {
            name = str_sub(name, i + 1, name.len - i - 1);
            break;
        }
    }
    for (int si = 0; si < SLANG_NUM; si++) {
        const slang_t sl = (slang_t)si;
        if (!(slangs & SLANG_BIT(sl))) {
            continue;
        }
#if defined(__APPLE__)
        if ((sl != SLANG_METAL_MACOS) && (sl != SLANG_METAL_IOS)) {
            continue;   // metal_sim: source code, as sokol-shdc
        }
#else
        if (slang_family(sl) != FAMILY_HLSL) {
            continue;
        }
        if (!load_d3dcompiler()) {
            src_loc_t loc = { DIAG_FILE_SKCC, 0, 0 };
            diag_warning(d, loc, "can't load d3dcompiler_47.dll, writing source code");
            continue;
        }
#endif
        for (int sn = 0; sn < n; sn++) {
            const input_snippet_t* s = &inp->snippets.items[sn];
            str_t src = sources[si * n + sn];
            if (src.len == 0) {
                continue;
            }
#if defined(__APPLE__)
            str_t base = fs_join(a, tmp_dir, str_fmt(a, "%.*s_%s_%.*s", STR_ARG(name), slang_name(sl), STR_ARG(s->name)));
            mtl_result_t res = metal_compile(&out[si * n + sn], a, d, s->loc, sl, src, base);
            ok &= (res != MTL_ERROR);
            if (res == MTL_NO_TOOL) {
                break;      // one warning per slang, source code for all snippets
            }
#else
            (void)tmp_dir;
            ok &= d3d_compile(&out[si * n + sn], a, d, s->loc, sl, snippet_stage(s->kind), src);
#endif
        }
    }
#else
    (void)a; (void)d; (void)inp; (void)slangs; (void)sources; (void)output_path; (void)tmp_dir;
#endif
    return ok;
}
