// LLM maintained
// back_bytecode (--bytecode): HLSL and Metal bytecode with the platform tools,
// as sokol-shdc: D3DCompile from d3dcompiler_47.dll on Windows, xcrun metal
// and metallib on macOS. On other hosts there is no bytecode.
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

_skcc_str_t bytecode_error_msg(_skcc_str_t line) {
    static const char* keys[] = { ": error", ": fatal error" };
    for (int i = 1; i < line.len; i++) {
        const char prev = line.ptr[i - 1];
        if (!(((prev >= '0') && (prev <= '9')) || (prev == ')'))) {
            continue;
        }
        for (int k = 0; k < _SKCC_COUNTOF(keys); k++) {
            const int n = (int)strlen(keys[k]);
            if (((i + n) <= line.len) && (memcmp(line.ptr + i, keys[k], (size_t)n) == 0)) {
                int j = i + n;
                while ((j < line.len) && (line.ptr[j] != ':')) {
                    j++;
                }
                j = (j < line.len) ? (j + 1) : j;
                return _skcc_str_trim(_skcc_str_sub(line, j, line.len - j));
            }
        }
    }
    return _SKCC_STR("");
}

#if defined(__APPLE__) || defined(_WIN32)
// next line of a tool output, false at the end
static bool next_line(_skcc_str_t* rest, _skcc_str_t* line) {
    if (rest->len == 0) {
        return false;
    }
    int n = _skcc_str_find_char(*rest, '\n');
    n = (n < 0) ? rest->len : n;
    *line = _skcc_str_sub(*rest, 0, n);
    *rest = (n < rest->len) ? _skcc_str_sub(*rest, n + 1, rest->len - n - 1) : _skcc_str_sub(*rest, n, 0);
    return true;
}

// reports the compiler errors of a tool output, returns the number of errors
static int report_errors(_skcc_diag_t* d, _skcc_src_loc_t loc, const char* tool, _skcc_str_t output) {
    int n = 0;
    _skcc_str_t rest = output;
    _skcc_str_t line;
    while (next_line(&rest, &line)) {
        _skcc_str_t msg = bytecode_error_msg(line);
        if (msg.len > 0) {
            _skcc_diag_error(d, loc, "%s: %.*s", tool, _SKCC_STR_ARG(msg));
            n++;
        }
    }
    return n;
}
#endif

#if defined(__APPLE__)
// path in single quotes for the shell
static _skcc_str_t shell_quote(_skcc_arena_t* a, _skcc_str_t s) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, a);
    _skcc_sb_putc(&sb, '\'');
    for (int i = 0; i < s.len; i++) {
        if (s.ptr[i] == '\'') {
            _skcc_sb_puts(&sb, "'\\''");
        } else {
            _skcc_sb_putc(&sb, s.ptr[i]);
        }
    }
    _skcc_sb_putc(&sb, '\'');
    return _skcc_sb_str(&sb);
}

// runs a command, output: stdout and stderr; returns the exit code
static int run(_skcc_arena_t* a, _skcc_str_t cmd, _skcc_str_t* output) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, a);
    int code = -1;
    FILE* p = popen(_skcc_str_cstr(a, _skcc_str_fmt(a, "%.*s 2>&1", _SKCC_STR_ARG(cmd))), "r");
    if (p) {
        char buf[1024];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), p)) > 0) {
            for (size_t i = 0; i < n; i++) {
                _skcc_sb_putc(&sb, buf[i]);
            }
        }
        code = pclose(p);
    }
    *output = _skcc_sb_str(&sb);
    return code;
}

typedef enum {
    MTL_OK,
    MTL_ERROR,          // compile error (reported)
    MTL_NO_TOOL,        // the tool does not run (warning reported, source code)
} mtl_result_t;

// a failed tool: the compiler errors, or a warning and source code when the tool does not run
static mtl_result_t tool_failed(_skcc_diag_t* d, _skcc_src_loc_t loc, const char* tool, _skcc_str_t output) {
    if (report_errors(d, loc, tool, output) > 0) {
        return MTL_ERROR;
    }
    _skcc_str_t rest = output;
    _skcc_str_t first = _SKCC_STR("");
    next_line(&rest, &first);
    _skcc_diag_warning(d, loc, "failed to run Metal tool '%s', writing source code (%.*s)", tool, _SKCC_STR_ARG(first));
    return MTL_NO_TOOL;
}

static mtl_result_t metal_compile(_skcc_str_t* out, _skcc_arena_t* a, _skcc_diag_t* d, _skcc_src_loc_t loc, _skcc_slang_t sl, _skcc_str_t src, _skcc_str_t base) {
    const bool macos = (sl == _SKCC_SLANG_METAL_MACOS);
    const char* sdk = macos ? "macosx" : "iphoneos";
    const char* std = macos ? "-mmacosx-version-min=10.11 -std=macos-metal1.2" : "-miphoneos-version-min=9.0 -std=ios-metal2.0";
    _skcc_str_t src_path = _skcc_str_fmt(a, "%.*s.metal", _SKCC_STR_ARG(base));
    _skcc_str_t air_path = _skcc_str_fmt(a, "%.*s.air", _SKCC_STR_ARG(base));
    _skcc_str_t lib_path = _skcc_str_fmt(a, "%.*s.metallib", _SKCC_STR_ARG(base));
    if (!fs_write_file(src_path, src.ptr, (size_t)src.len)) {
        _skcc_diag_error(d, loc, "can't write file '%.*s'", _SKCC_STR_ARG(src_path));
        return MTL_ERROR;
    }
    _skcc_str_t output;
    mtl_result_t res = MTL_OK;
    _skcc_str_t cc = _skcc_str_fmt(a, "xcrun --sdk %s metal -arch air64 -emit-llvm -ffast-math -c %s -o %.*s %.*s", sdk, std,
        _SKCC_STR_ARG(shell_quote(a, air_path)), _SKCC_STR_ARG(shell_quote(a, src_path)));
    if (run(a, cc, &output) != 0) {
        res = tool_failed(d, loc, "metal", output);
    } else {
        _skcc_str_t link = _skcc_str_fmt(a, "xcrun --sdk %s metallib -o %.*s %.*s", sdk, _SKCC_STR_ARG(shell_quote(a, lib_path)), _SKCC_STR_ARG(shell_quote(a, air_path)));
        if (run(a, link, &output) != 0) {
            res = tool_failed(d, loc, "metallib", output);
        } else if (!fs_read_file(a, lib_path, out)) {
            _skcc_diag_warning(d, loc, "can't read Metal bytecode file '%.*s', writing source code", _SKCC_STR_ARG(lib_path));
            *out = _SKCC_STR("");
        }
    }
    remove(_skcc_str_cstr(a, src_path));
    remove(_skcc_str_cstr(a, air_path));
    remove(_skcc_str_cstr(a, lib_path));
    return res;
}
#endif

#if defined(_WIN32)
static _skcc_stage_t snippet_stage(_skcc_snippet_kind_t k) {
    return (k == _SKCC_SNIPPET_VS) ? _SKCC_STAGE_VS : (k == _SKCC_SNIPPET_FS) ? _SKCC_STAGE_FS : _SKCC_STAGE_CS;
}

// as out_hlsl_target()
static const char* d3d_target(_skcc_slang_t sl, _skcc_stage_t st) {
    static const char* t4[_SKCC_STAGE_NUM] = { "vs_4_0", "ps_4_0", "cs_4_0" };
    static const char* t5[_SKCC_STAGE_NUM] = { "vs_5_0", "ps_5_0", "cs_5_0" };
    return (sl == _SKCC_SLANG_HLSL4) ? t4[st] : t5[st];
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

static bool d3d_compile(_skcc_str_t* out, _skcc_arena_t* a, _skcc_diag_t* d, _skcc_src_loc_t loc, _skcc_slang_t sl, _skcc_stage_t st, _skcc_str_t src) {
    ID3DBlob* code = 0;
    ID3DBlob* errors = 0;
    HRESULT hr = d3d_compile_func(src.ptr, (SIZE_T)src.len, 0, 0, 0, "main", d3d_target(sl, st),
        D3DCOMPILE_PACK_MATRIX_COLUMN_MAJOR | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    bool ok = true;
    if (FAILED(hr)) {
        _skcc_str_t text = _SKCC_STR("");
        if (errors) {
            // the error text ends with a 0
            const char* ptr = (const char*)ID3D10Blob_GetBufferPointer(errors);
            int len = (int)ID3D10Blob_GetBufferSize(errors);
            while ((len > 0) && (ptr[len - 1] == 0)) {
                len--;
            }
            text = _skcc_str_dup(a, (_skcc_str_t){ ptr, len });
        }
        if (report_errors(d, loc, "D3DCompile", text) == 0) {
            _skcc_diag_error(d, loc, "D3DCompile failed (HRESULT 0x%08lx): %.*s", (unsigned long)hr, _SKCC_STR_ARG(_skcc_str_trim(text)));
        }
        ok = false;
    } else if (code) {
        *out = _skcc_str_dup(a, (_skcc_str_t){ (const char*)ID3D10Blob_GetBufferPointer(code), (int)ID3D10Blob_GetBufferSize(code) });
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

bool back_bytecode(_skcc_str_t* out, _skcc_arena_t* a, _skcc_diag_t* d, const _skcc_input_t* inp, uint32_t slangs, const _skcc_str_t* sources, _skcc_str_t output_path, _skcc_str_t tmp_dir) {
    const int n = inp->snippets.len;
    memset(out, 0, sizeof(_skcc_str_t) * (size_t)_SKCC_SLANG_NUM * (size_t)_SKCC_MAX(n, 1));
    bool ok = true;
#if defined(__APPLE__) || defined(_WIN32)
    _skcc_str_t name = output_path;
    for (int i = name.len - 1; i >= 0; i--) {
        if ((name.ptr[i] == '/') || (name.ptr[i] == '\\')) {
            name = _skcc_str_sub(name, i + 1, name.len - i - 1);
            break;
        }
    }
    for (int si = 0; si < _SKCC_SLANG_NUM; si++) {
        const _skcc_slang_t sl = (_skcc_slang_t)si;
        if (!(slangs & _SKCC_SLANG_BIT(sl))) {
            continue;
        }
#if defined(__APPLE__)
        if ((sl != _SKCC_SLANG_METAL_MACOS) && (sl != _SKCC_SLANG_METAL_IOS)) {
            continue;   // metal_sim: source code, as sokol-shdc
        }
#else
        if (_skcc_slang_family(sl) != _SKCC_FAMILY_HLSL) {
            continue;
        }
        if (!load_d3dcompiler()) {
            _skcc_src_loc_t loc = { _SKCC_DIAG_FILE_SKCC, 0, 0 };
            _skcc_diag_warning(d, loc, "can't load d3dcompiler_47.dll, writing source code");
            continue;
        }
#endif
        for (int sn = 0; sn < n; sn++) {
            const _skcc_input_snippet_t* s = &inp->snippets.items[sn];
            _skcc_str_t src = sources[si * n + sn];
            if (src.len == 0) {
                continue;
            }
#if defined(__APPLE__)
            _skcc_str_t base = _skcc_str_path_join(a, tmp_dir, _skcc_str_fmt(a, "%.*s_%s_%.*s", _SKCC_STR_ARG(name), _skcc_slang_name(sl), _SKCC_STR_ARG(s->name)));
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
