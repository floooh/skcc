// LLM maintained
#include "pipe.h"
#include "test.h"
#include "front/parse.h"
#include "front/pp.h"
#include "spirv/lower.h"
#include "back/glsl.h"
#include <string.h>

static bool read_mem(void* user, arena_t* a, str_t path, str_t* out_text) {
    (void)a;
    (void)path;
    *out_text = str_from_cstr((const char*)user);
    return true;
}

static str_t first_error(const pipe_t* p) {
    for (int i = 0; i < p->diag.msgs.len; i++) {
        if (p->diag.msgs.items[i].kind == DIAG_ERROR) {
            return p->diag.msgs.items[i].msg;
        }
    }
    return STR("");
}

static bool is_stage(const input_snippet_t* s) {
    return (s->kind == SNIPPET_VS) || (s->kind == SNIPPET_FS) || (s->kind == SNIPPET_CS);
}

static bool front(pipe_t* p, int i) {
    arena_t* a = t_arena();
    const input_snippet_t* s = &p->input.snippets.items[i];
    input_source_t src;
    input_assemble(&p->input, i, FAMILY_GLSL, 0, 0, a, &src);
    token_arr_t raw = { 0 };
    token_arr_t toks = { 0 };
    if (!lex_run(a, &p->diag, src.text, src.line_locs.items, src.line_locs.len, &raw)) {
        return false;
    }
    if (!pp_run(a, &p->diag, &raw, &toks)) {
        return false;
    }
    lex_classify_keywords(&toks);
    int num_errors = p->diag.num_errors;
    ast_node_t* root = parse_run(a, &p->diag, &toks);
    if (p->diag.num_errors > num_errors) {
        return false;
    }
    stage_t stage = (s->kind == SNIPPET_VS) ? STAGE_VS : (s->kind == SNIPPET_FS) ? STAGE_FS : STAGE_CS;
    if (!sema_run(&p->sema[i], a, &p->diag, root, stage)) {
        return false;
    }
    return lower_run(&p->sema[i], a, &p->diag, &p->mods[i]);
}

str_t pipe_run(pipe_t* p, const char* src, uint32_t slangs, pipe_stop_t stop) {
    arena_t* a = t_arena();
    memset(p, 0, sizeof(*p));
    diag_init(&p->diag, a);
    if (!input_parse(&p->input, a, &p->diag, STR("test.glsl"), read_mem, (void*)src)) {
        return first_error(p);
    }
    int n = p->num_snippets = p->input.snippets.len;
    int nn = SKCC_MAX(n, 1);
    p->sema = ARENA_NEW_N(a, sema_t, nn);
    p->mods = ARENA_NEW_N(a, spv_module_t, nn);
    p->stages = ARENA_NEW_N(a, refl_stage_t, nn);
    p->stage_ok = ARENA_NEW_N(a, bool, nn);
    memset(p->sema, 0, sizeof(sema_t) * (size_t)nn);
    memset(p->mods, 0, sizeof(spv_module_t) * (size_t)nn);
    memset(p->stages, 0, sizeof(refl_stage_t) * (size_t)nn);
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
            ok &= refl_stage(&p->stages[i], a, &p->diag, &p->mods[i], &p->sema[i], &p->input, i);
        }
    }
    if (!ok) {
        return first_error(p);
    }
    typedef const refl_stage_t* prog_stages_t[STAGE_NUM];
    prog_stages_t* ps = ARENA_NEW_N(a, prog_stages_t, SKCC_MAX(p->input.programs.len, 1));
    for (int i = 0; i < p->input.programs.len; i++) {
        const input_program_t* prog = &p->input.programs.items[i];
        int ids[STAGE_NUM] = { prog->vs, prog->fs, prog->cs };
        for (int s = 0; s < STAGE_NUM; s++) {
            ps[i][s] = (ids[s] >= 0) ? &p->stages[ids[s]] : 0;
        }
    }
    if (!refl_programs(&p->refl, a, &p->diag, &p->input, ps)) {
        return first_error(p);
    }
    if (stop == PIPE_REFLECT) {
        return first_error(p);
    }
    size_t num_src = (size_t)SLANG_NUM * (size_t)nn;
    p->sources = ARENA_NEW_N(a, str_t, num_src);
    p->src_stages = ARENA_NEW_N(a, const refl_stage_t*, num_src);
    memset(p->sources, 0, sizeof(str_t) * num_src);
    memset(p->src_stages, 0, sizeof(void*) * num_src);
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        if (!(slangs & SLANG_BIT(sl))) {
            continue;
        }
        for (int i = 0; i < n; i++) {
            if (!p->stage_ok[i]) {
                continue;
            }
            const input_snippet_t* s = &p->input.snippets.items[i];
            p->src_stages[sl * n + i] = &p->stages[i];
            ok &= glsl_gen(&p->sources[sl * n + i], a, &p->diag, s->loc, &p->mods[i], &p->stages[i], (slang_t)sl, s->opts[OPTS_GLSL]);
        }
    }
    return first_error(p);
}

str_t pipe_source(const pipe_t* p, slang_t slang, const char* snippet) {
    int i = input_find_snippet(&p->input, str_from_cstr(snippet));
    if ((i < 0) || !p->sources) {
        return STR("");
    }
    return p->sources[(int)slang * p->num_snippets + i];
}

const refl_program_t* pipe_program(const pipe_t* p, const char* name) {
    for (int i = 0; i < p->refl.programs.len; i++) {
        if (str_eq(p->refl.programs.items[i].name, str_from_cstr(name))) {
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
    d.output_path = str_from_cstr(output);
    d.cmdline = STR("skcc -i test.glsl");
    d.genver = 1;
    return d;
}
