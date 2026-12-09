// LLM maintained
#include "pipe.h"
#include "test.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// the pipe of the current test (shared by the test files)
static pipe_t tp;

#define TOOLS SKCC_TEST_DIR "/../.tools/bin/"
#define TMP_SPV SKCC_TEST_DIR "/../.fibs/skcc-pipe-test.spv"

static _skcc_input_read_t read_mem(void* user, _skcc_arena_t* a, _skcc_str_t path) {
    (void)a;
    (void)path;
    return (_skcc_input_read_t){ .ok = true, .text = _skcc_str_from_cstr((const char*)user) };
}

static _skcc_str_t first_error(const pipe_t* p) {
    for (int i = 0; i < p->diag.msgs.len; i++) {
        if (p->diag.msgs.items[i].kind == _SKCC_DIAG_ERROR) {
            return p->diag.msgs.items[i].msg;
        }
    }
    return _SKCC_STR("");
}

static bool is_stage(const _skcc_input_snippet_t* s) {
    return (s->kind == _SKCC_SNIPPET_VS) || (s->kind == _SKCC_SNIPPET_FS) || (s->kind == _SKCC_SNIPPET_CS);
}

static bool front(pipe_t* p, int i) {
    _skcc_arena_t* a = t_arena();
    const _skcc_input_snippet_t* s = &p->input.snippets.items[i];
    _skcc_input_source_t src = _skcc_input_assemble(&p->input, i, _SKCC_FAMILY_GLSL, 0, 0, a);
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t toks = { 0 };
    if (!_skcc_lex_run(a, &p->diag, src.text, src.line_locs.items, src.line_locs.len, &raw)) {
        return false;
    }
    if (!_skcc_pp_run(a, &p->diag, &raw, &toks)) {
        return false;
    }
    _skcc_lex_classify_keywords(&toks);
    int num_errors = p->diag.num_errors;
    _skcc_ast_node_t* root = _skcc_parse_run(a, &p->diag, &toks);
    if (p->diag.num_errors > num_errors) {
        return false;
    }
    _skcc_stage_t stage = (s->kind == _SKCC_SNIPPET_VS) ? _SKCC_STAGE_VS : (s->kind == _SKCC_SNIPPET_FS) ? _SKCC_STAGE_FS : _SKCC_STAGE_CS;
    if (!_skcc_sema_run(&p->sema[i], a, &p->diag, root, stage)) {
        return false;
    }
    if (!_skcc_lower_run(&p->sema[i], a, &p->diag, &p->mods[i])) {
        return false;
    }
    if (!p->no_opt) {
        _skcc_opt_run(&p->mods[i]);
    }
    return true;
}

_skcc_str_t pipe_run(pipe_t* p, const char* src, uint32_t slangs, pipe_stop_t stop) {
    _skcc_arena_t* a = t_arena();
    bool no_opt = p->no_opt;
    memset(p, 0, sizeof(*p));
    p->no_opt = no_opt;
    _skcc_diag_init(&p->diag, a);
    if (!_skcc_input_parse(&p->input, a, &p->diag, _SKCC_STR("test.glsl"), read_mem, (void*)src)) {
        return first_error(p);
    }
    int n = p->num_snippets = p->input.snippets.len;
    int nn = _SKCC_MAX(n, 1);
    p->sema = _SKCC_ARENA_NEW_N(a, _skcc_sema_t, nn);
    p->mods = _SKCC_ARENA_NEW_N(a, _skcc_spv_module_t, nn);
    p->stages = _SKCC_ARENA_NEW_N(a, _skcc_refl_stage_t, nn);
    p->stage_ok = _SKCC_ARENA_NEW_N(a, bool, nn);
    memset(p->sema, 0, sizeof(_skcc_sema_t) * (size_t)nn);
    memset(p->mods, 0, sizeof(_skcc_spv_module_t) * (size_t)nn);
    memset(p->stages, 0, sizeof(_skcc_refl_stage_t) * (size_t)nn);
    memset(p->stage_ok, 0, sizeof(bool) * (size_t)nn);
    bool ok = true;
    for (int i = 0; i < n; i++) {
        if (is_stage(&p->input.snippets.items[i])) {
            p->stage_ok[i] = front(p, i);
            ok &= p->stage_ok[i];
        }
    }
    if (!ok) {
        return first_error(p);
    }
    for (int i = 0; i < n; i++) {
        if (p->stage_ok[i]) {
            _skcc_refl_stage_res_t rs = _skcc_refl_stage(a, &p->diag, &p->mods[i], &p->sema[i], &p->input, i);
            p->stages[i] = rs.stage;
            ok &= rs.ok;
        }
    }
    if (!ok) {
        return first_error(p);
    }
    typedef const _skcc_refl_stage_t* prog_stages_t[_SKCC_STAGE_NUM];
    prog_stages_t* ps = _SKCC_ARENA_NEW_N(a, prog_stages_t, _SKCC_MAX(p->input.programs.len, 1));
    for (int i = 0; i < p->input.programs.len; i++) {
        const _skcc_input_program_t* prog = &p->input.programs.items[i];
        int ids[_SKCC_STAGE_NUM] = { prog->vs, prog->fs, prog->cs };
        for (int s = 0; s < _SKCC_STAGE_NUM; s++) {
            ps[i][s] = (ids[s] >= 0) ? &p->stages[ids[s]] : 0;
        }
    }
    _skcc_refl_programs_res_t rp = _skcc_refl_programs(a, &p->diag, &p->input, ps);
    p->refl = rp.refl;
    if (!rp.ok) {
        return first_error(p);
    }
    if (stop == PIPE_REFLECT) {
        return first_error(p);
    }
    size_t num_src = (size_t)_SKCC_SLANG_NUM * (size_t)nn;
    p->sources = _SKCC_ARENA_NEW_N(a, _skcc_str_t, num_src);
    p->src_stages = _SKCC_ARENA_NEW_N(a, const _skcc_refl_stage_t*, num_src);
    memset(p->sources, 0, sizeof(_skcc_str_t) * num_src);
    memset(p->src_stages, 0, sizeof(void*) * num_src);
    for (int sl = 0; sl < _SKCC_SLANG_NUM; sl++) {
        if (!(slangs & _SKCC_SLANG_BIT(sl))) {
            continue;
        }
        for (int i = 0; i < n; i++) {
            if (!p->stage_ok[i]) {
                continue;
            }
            const _skcc_input_snippet_t* s = &p->input.snippets.items[i];
            p->src_stages[sl * n + i] = &p->stages[i];
            _skcc_back_res_t r = _skcc_back_gen(a, &p->diag, s->loc, &p->mods[i], &p->stages[i], (_skcc_slang_t)sl, s->opts);
            p->sources[sl * n + i] = r.src;
            ok &= r.ok;
        }
    }
    return first_error(p);
}

_skcc_str_t pipe_source(const pipe_t* p, _skcc_slang_t slang, const char* snippet) {
    int i = _skcc_input_find_snippet(&p->input, _skcc_str_from_cstr(snippet));
    if ((i < 0) || !p->sources) {
        return _SKCC_STR("");
    }
    return p->sources[(int)slang * p->num_snippets + i];
}

const _skcc_refl_program_t* pipe_program(const pipe_t* p, const char* name) {
    for (int i = 0; i < p->refl.programs.len; i++) {
        if (_skcc_str_eq(p->refl.programs.items[i].name, _skcc_str_from_cstr(name))) {
            return &p->refl.programs.items[i];
        }
    }
    return 0;
}

out_desc_t pipe_out_desc(const pipe_t* p, uint32_t slangs, const char* output) {
    out_desc_t d;
    memset(&d, 0, sizeof(d));
    d.inp = &p->input;
    d.refl = &p->refl;
    d.slangs = slangs;
    d.sources = p->sources;
    d.stages = p->src_stages;
    d.num_snippets = p->num_snippets;
    d.output_path = _skcc_str_from_cstr(output);
    d.cmdline = _SKCC_STR("skcc -i test.glsl");
    d.genver = 1;
    return d;
}

int pipe_count_op(const _skcc_spv_module_t* m, uint16_t op) {
    int n = 0;
    for (int s = 0; s < _SKCC_SPV_SEC_NUM; s++) {
        for (const _skcc_spv_inst_t* i = m->sections[s].first; i; i = i->next) {
            n += (i->op == op) ? 1 : 0;
        }
    }
    for (const _skcc_spv_func_t* f = m->first_func; f; f = f->next) {
        for (const _skcc_spv_block_t* b = f->first; b; b = b->next) {
            for (const _skcc_spv_inst_t* i = b->insts.first; i; i = i->next) {
                n += (i->op == op) ? 1 : 0;
            }
        }
    }
    return n;
}

int pipe_count_funcs(const _skcc_spv_module_t* m) {
    int n = 0;
    for (const _skcc_spv_func_t* f = m->first_func; f; f = f->next) {
        n++;
    }
    return n;
}

_skcc_spv_module_t* pipe_module(pipe_t* p, const char* snippet) {
    int i = _skcc_input_find_snippet(&p->input, _skcc_str_from_cstr(snippet));
    return (i >= 0) ? &p->mods[i] : 0;
}

// the oracle commands use a POSIX shell: no oracles on Windows
static bool tool_exists(const char* path) {
#if defined(_WIN32)
    (void)path;
    return false;
#else
    FILE* f = fopen(path, "rb");
    if (f) {
        fclose(f);
    }
    return f != 0;
#endif
}

// true when a command runs without error, checked once (state: -1 unknown)
static bool probe(int* state, const char* cmd) {
#if defined(_WIN32)
    (void)cmd;
    *state = 0;
#else
    if (*state < 0) {
        *state = (system(cmd) == 0) ? 1 : 0;
    }
#endif
    return *state == 1;
}

// the Metal compiler runs (the Metal toolchain can be missing, for example on CI runners)
static bool metal_works(bool macos) {
    static int state[2] = { -1, -1 };
    const char* path = SKCC_TEST_DIR "/../.fibs/skcc-probe.metal";
    if ((state[macos] < 0) && tool_exists("/usr/bin/xcrun")) {
        const char* src = "kernel void probe() {}\n";
        fs_write_file(_skcc_str_from_cstr(path), src, strlen(src));
    }
    return tool_exists("/usr/bin/xcrun") && probe(&state[macos], macos
        ? "xcrun -sdk macosx metal -c '" SKCC_TEST_DIR "/../.fibs/skcc-probe.metal' -o /dev/null > /dev/null 2>&1"
        : "xcrun -sdk iphoneos metal -c '" SKCC_TEST_DIR "/../.fibs/skcc-probe.metal' -o /dev/null > /dev/null 2>&1");
}

// Deno's WebGPU has an adapter (not on CI runners without a GPU)
static bool deno_webgpu_works(void) {
    static int state = -1;
    return probe(&state, "deno run --unstable-webgpu --allow-read '" SKCC_TEST_DIR "/wgsl_check.js' > /dev/null 2>&1");
}

bool pipe_spirv_valid(const _skcc_spv_module_t* m) {
    if (!tool_exists(TOOLS "spirv-val")) {
        return true;
    }
    _skcc_spv_words_t w = { 0 };
    _skcc_spv_write(m, t_arena(), &w);
    if (!fs_write_file(_SKCC_STR(TMP_SPV), w.items, sizeof(uint32_t) * (size_t)w.len)) {
        return false;
    }
    if (system("'" TOOLS "spirv-val' --target-env vulkan1.0 '" TMP_SPV "'") != 0) {
        _skcc_strbuf_t sb;
        _skcc_sb_init(&sb, t_arena());
        _skcc_spv_dump(m, &sb);
        fprintf(stderr, "%.*s", _SKCC_STR_ARG(_skcc_sb_str(&sb)));
        return false;
    }
    return true;
}

#define METAL_WARN "-Wall -Werror=unused-variable -Werror=unused-const-variable"

// oracle command for a source file of a slang, "" when the oracle is missing
static const char* oracle(_skcc_slang_t sl, const char* st, const char* path, char* cmd, size_t size) {
    switch (_skcc_slang_family(sl)) {
        case _SKCC_FAMILY_GLSL:
            if (!tool_exists(TOOLS "glslangValidator")) {
                return "";
            }
            snprintf(cmd, size, "'" TOOLS "glslangValidator' '%s' > /dev/null", path);
            return cmd;
        case _SKCC_FAMILY_HLSL:
            if (!tool_exists(TOOLS "glslangValidator")) {
                return "";
            }
            snprintf(cmd, size, "'" TOOLS "glslangValidator' -D -V -e main -S %s -o /dev/null '%s' > /dev/null", st, path);
            return cmd;
        case _SKCC_FAMILY_MSL:
            if (!metal_works(sl == _SKCC_SLANG_METAL_MACOS)) {
                return "";
            }
            // MSL 1.2 as SPIRV-Cross; iOS 2.0 for dual-source blending; unused variables are errors
            if (sl == _SKCC_SLANG_METAL_MACOS) {
                snprintf(cmd, size, "xcrun -sdk macosx metal -std=macos-metal1.2 " METAL_WARN " -c '%s' -o /dev/null", path);
            } else {
                snprintf(cmd, size, "xcrun -sdk iphoneos metal -std=ios-metal2.0 " METAL_WARN " -c '%s' -o /dev/null", path);
            }
            return cmd;
        case _SKCC_FAMILY_WGSL:
            // naga, or naga inside Deno's WebGPU
            if (tool_exists(TOOLS "naga")) {
                snprintf(cmd, size, "'" TOOLS "naga' '%s' > /dev/null", path);
            } else if (deno_webgpu_works()) {
                snprintf(cmd, size, "deno run --unstable-webgpu --allow-read '" SKCC_TEST_DIR "/wgsl_check.js' '%s'", path);
            } else {
                return "";
            }
            return cmd;
        case _SKCC_FAMILY_SPIRV:
            if (!tool_exists(TOOLS "spirv-val")) {
                return "";
            }
            snprintf(cmd, size, "'" TOOLS "spirv-val' --target-env vulkan1.0 '%s'", path);
            return cmd;
        default:
            return "";
    }
}

bool pipe_src_valid(const pipe_t* p) {
    if (!p->sources) {
        return true;
    }
    static const char* exts[_SKCC_FAMILY_NUM] = { "", "hlsl", "metal", "wgsl", "spv" };
    for (int sl = 0; sl < _SKCC_SLANG_NUM; sl++) {
        for (int i = 0; i < p->num_snippets; i++) {
            _skcc_str_t src = p->sources[sl * p->num_snippets + i];
            if (src.len == 0) {
                continue;
            }
            const _skcc_input_snippet_t* s = &p->input.snippets.items[i];
            const char* st = (s->kind == _SKCC_SNIPPET_VS) ? "vert" : (s->kind == _SKCC_SNIPPET_FS) ? "frag" : "comp";
            _skcc_family_t f = _skcc_slang_family((_skcc_slang_t)sl);
            char path[512];
            snprintf(path, sizeof(path), SKCC_TEST_DIR "/../.fibs/skcc-pipe-test.%s", (f == _SKCC_FAMILY_GLSL) ? st : exts[f]);
            char cmd[1024];
            const char* c = oracle((_skcc_slang_t)sl, st, path, cmd, sizeof(cmd));
            if (c[0] == 0) {
                continue;
            }
            if (!fs_write_file(_skcc_str_from_cstr(path), src.ptr, (size_t)src.len)) {
                return false;
            }
            if (system(c) != 0) {
                if (f == _SKCC_FAMILY_SPIRV) {
                    fprintf(stderr, "invalid %s output\n", _skcc_slang_name((_skcc_slang_t)sl));
                } else {
                    fprintf(stderr, "invalid %s output:\n%.*s", _skcc_slang_name((_skcc_slang_t)sl), _SKCC_STR_ARG(src));
                }
                return false;
            }
        }
    }
    return true;
}

bool pipe_has_warning(const pipe_t* p, const char* text) {
    for (int i = 0; i < p->diag.msgs.len; i++) {
        const _skcc_diag_msg_t* m = &p->diag.msgs.items[i];
        if ((m->kind == _SKCC_DIAG_WARNING) && pipe_has(m->msg, text)) {
            return true;
        }
    }
    return false;
}
