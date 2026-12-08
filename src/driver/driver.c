// LLM maintained
#include "driver/driver.h"
#include "front/input.h"
#include "front/lex.h"
#include "front/pp.h"
#include "front/parse.h"
#include "front/sema.h"
#include "spirv/lower.h"
#include "spirv/reflect.h"
#include "opt/opt.h"
#include "back/back.h"
#include "back/bytecode.h"
#include "out/out.h"
#include "out/clang.h"
#include "out/zig.h"
#include "out/bare.h"
#include "out/yaml.h"
#include "base/fs.h"
#include <stdio.h>

// result of one stage snippet in one family
typedef struct {
    bool ok;
    sema_t sema;
    spv_module_t mod;
    refl_stage_t refl;
    bool refl_ok;
} stage_out_t;

typedef struct {
    const options_t* opts;
    arena_t arena;
    diag_t diag;
    input_t input;
    strbuf_t dump;
    int num_snippets;
    stage_out_t* outs;      // [family * num_snippets + snippet]
} job_t;

static const src_loc_t no_loc = { DIAG_FILE_SKCC, 0, 0 };

static int finish(job_t* job, int code) {
    diag_print(&job->diag, stderr);
    if (job->dump.len > 0) {
        fwrite(job->dump.buf, 1, (size_t)job->dump.len, stdout);
    }
    if ((code == SKCC_EXIT_OK) && diag_has_errors(&job->diag)) {
        code = SKCC_EXIT_USER_ERROR;
    }
    arena_free(&job->arena);
    return code;
}

static stage_out_t* stage_out(job_t* job, family_t f, int snippet) {
    return &job->outs[(int)f * job->num_snippets + snippet];
}

static bool dump_phase(job_t* job, stop_after_t phase, int snippet, family_t family) {
    if (job->opts->stop_after != phase) {
        return false;
    }
    const input_snippet_t* s = &job->input.snippets.items[snippet];
    sb_printf(&job->dump, "// %s %.*s (%s)\n", snippet_kind_name(s->kind), STR_ARG(s->name), family_name(family));
    return true;
}

// front end and lowering for one stage snippet and family
static bool run_front(job_t* job, int snippet, family_t family) {
    const options_t* o = job->opts;
    stage_out_t* so = stage_out(job, family, snippet);
    input_source_t src;
    input_assemble(&job->input, snippet, family, o->defines.items, o->defines.len, &job->arena, &src);
    token_arr_t raw = { 0 };
    if (!lex_run(&job->arena, &job->diag, src.text, src.line_locs.items, src.line_locs.len, &raw)) {
        return false;
    }
    if (dump_phase(job, STOP_LEX, snippet, family)) {
        lex_dump(&raw, &job->dump);
        return true;
    }
    token_arr_t toks = { 0 };
    if (!pp_run(&job->arena, &job->diag, &raw, &toks)) {
        return false;
    }
    if (dump_phase(job, STOP_PP, snippet, family)) {
        lex_dump_text(&toks, &job->dump);
        return true;
    }
    lex_classify_keywords(&toks);
    int num_errors = job->diag.num_errors;
    ast_node_t* root = parse_run(&job->arena, &job->diag, &toks);
    if (job->diag.num_errors > num_errors) {
        return false;
    }
    if (dump_phase(job, STOP_PARSE, snippet, family)) {
        ast_dump(root, &job->dump);
        return true;
    }
    const input_snippet_t* s = &job->input.snippets.items[snippet];
    stage_t stage = (s->kind == SNIPPET_VS) ? STAGE_VS : (s->kind == SNIPPET_FS) ? STAGE_FS : STAGE_CS;
    if (!sema_run(&so->sema, &job->arena, &job->diag, root, stage)) {
        return false;
    }
    if (dump_phase(job, STOP_SEMA, snippet, family)) {
        sema_dump(&so->sema, &job->dump);
        return true;
    }
    if (!lower_run(&so->sema, &job->arena, &job->diag, &so->mod)) {
        return false;
    }
    if ((o->stop_after != STOP_LOWER) && !o->no_opt) {
        opt_run(&so->mod);
    }
    if (o->save_spirv && (o->output.len > 0)) {
        spv_words_t words = { 0 };
        spv_write(&so->mod, &job->arena, &words);
        for (int sl = 0; sl < SLANG_NUM; sl++) {
            if ((o->slangs & SLANG_BIT(sl)) && (slang_family((slang_t)sl) == family)) {
                str_t path = str_fmt(&job->arena, "%.*s_%.*s_%s.spv", STR_ARG(o->output), STR_ARG(s->name), slang_name((slang_t)sl));
                if (!fs_write_file(path, words.items, sizeof(uint32_t) * (size_t)words.len)) {
                    diag_error(&job->diag, no_loc, "can't write file '%s'", path.ptr);
                    return false;
                }
            }
        }
    }
    if (dump_phase(job, STOP_LOWER, snippet, family) || dump_phase(job, STOP_OPT, snippet, family)) {
        spv_dump(&so->mod, &job->dump);
    }
    so->ok = true;
    return true;
}

// diagnostics of 'from' that 'to' doesn't have yet
static void merge_diags(diag_t* to, const diag_t* from) {
    for (int i = 0; i < from->msgs.len; i++) {
        const diag_msg_t* m = &from->msgs.items[i];
        bool found = false;
        for (int k = 0; (k < to->msgs.len) && !found; k++) {
            const diag_msg_t* t = &to->msgs.items[k];
            found = (t->kind == m->kind) && str_eq(t->msg, m->msg) && (t->loc.file == m->loc.file) && (t->loc.line == m->loc.line);
        }
        if (!found) {
            if (m->kind == DIAG_ERROR) {
                diag_error(to, m->loc, "%.*s", STR_ARG(m->msg));
            } else {
                diag_warning(to, m->loc, "%.*s", STR_ARG(m->msg));
            }
        }
    }
}

static bool is_stage_snippet(const input_snippet_t* s) {
    return (s->kind == SNIPPET_VS) || (s->kind == SNIPPET_FS) || (s->kind == SNIPPET_CS);
}

static bool write_output(job_t* job, const refl_t* refl, const str_t* sources, const refl_stage_t* const* stages, const str_t* bytecode) {
    const options_t* o = job->opts;
    bool bare = (o->format == FORMAT_BARE);
    bool yaml = (o->format == FORMAT_BARE_YAML);
    bool zig = (o->format == FORMAT_SOKOL_ZIG);
    if (!bare && !yaml && !zig && (o->format != FORMAT_SOKOL) && (o->format != FORMAT_SOKOL_IMPL) && (o->format != FORMAT_SOKOL_DECL)) {
        diag_error(&job->diag, no_loc, "output format '%s' is not implemented yet", format_name(o->format));
        return false;
    }
    out_desc_t d;
    memset(&d, 0, sizeof(d));
    d.inp = &job->input;
    d.refl = refl;
    d.slangs = o->slangs;
    d.sources = sources;
    d.stages = stages;
    d.bytecode = bytecode;
    d.num_snippets = job->num_snippets;
    d.output_path = o->output;
    d.module = o->module;
    d.cmdline = o->cmdline;
    d.no_log_cmdline = o->no_log_cmdline;
    d.genver = o->genver;
    d.reflection = o->reflection;
    d.ifdef = o->ifdef;
    d.impl = (o->format == FORMAT_SOKOL_IMPL);
    if (bare) {
        return out_bare(&job->arena, &job->diag, &d);
    }
    if (yaml) {
        return out_bare_yaml(&job->arena, &job->diag, &d);
    }
    str_t text = zig ? out_zig(&job->arena, &d) : out_clang(&job->arena, &d);
    if (!fs_write_file(o->output, text.ptr, (size_t)text.len)) {
        diag_error(&job->diag, no_loc, "can't write file '%.*s'", STR_ARG(o->output));
        return false;
    }
    return true;
}

int driver_run(const options_t* opts) {
    job_t job;
    memset(&job, 0, sizeof(job));
    job.opts = opts;
    arena_init(&job.arena, 0);
    diag_init(&job.diag, &job.arena);
    job.diag.fmt = opts->errfmt;
    sb_init(&job.dump, &job.arena);

    if (!input_parse(&job.input, &job.arena, &job.diag, opts->input, 0, 0)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if (opts->stop_after == STOP_INPUT) {
        input_dump(&job.input, &job.dump);
        return finish(&job, SKCC_EXIT_OK);
    }
    int n = job.num_snippets = job.input.snippets.len;
    size_t num_outs = (size_t)FAMILY_NUM * (size_t)SKCC_MAX(n, 1);
    job.outs = ARENA_NEW_N(&job.arena, stage_out_t, num_outs);
    memset(job.outs, 0, sizeof(stage_out_t) * num_outs);

    // families of the selected targets; the first one gives the reflection
    bool families[FAMILY_NUM] = { false };
    family_t primary = FAMILY_NUM;
    for (int s = 0; s < SLANG_NUM; s++) {
        if (opts->slangs & SLANG_BIT(s)) {
            families[slang_family((slang_t)s)] = true;
            if (primary == FAMILY_NUM) {
                primary = slang_family((slang_t)s);
            }
        }
    }
    // all stage snippets (sokol-shdc writes them all), each family
    bool ok = true;
    for (int f = 0; f < FAMILY_NUM; f++) {
        if (!families[f]) {
            continue;
        }
        for (int i = 0; i < n; i++) {
            if (is_stage_snippet(&job.input.snippets.items[i])) {
                ok &= run_front(&job, i, (family_t)f);
            }
        }
    }
    if (!ok) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if ((opts->stop_after >= STOP_LEX) && (opts->stop_after <= STOP_OPT)) {
        return finish(&job, SKCC_EXIT_OK);
    }

    // stage reflection; the other families add only new messages
    for (int f = 0; f < FAMILY_NUM; f++) {
        if (!families[f]) {
            continue;
        }
        diag_t scratch;
        diag_init(&scratch, &job.arena);
        scratch.files = job.diag.files;
        for (int i = 0; i < n; i++) {
            stage_out_t* so = stage_out(&job, (family_t)f, i);
            if (!so->ok) {
                continue;
            }
            so->refl_ok = refl_stage(&so->refl, &job.arena, (f == (int)primary) ? &job.diag : &scratch, &so->mod, &so->sema, &job.input, i);
            ok &= so->refl_ok;
        }
        merge_diags(&job.diag, &scratch);
    }
    if (!ok) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    // programs
    typedef const refl_stage_t* prog_stages_t[STAGE_NUM];
    prog_stages_t* prog_stages = ARENA_NEW_N(&job.arena, prog_stages_t, SKCC_MAX(job.input.programs.len, 1));
    for (int i = 0; i < job.input.programs.len; i++) {
        const input_program_t* p = &job.input.programs.items[i];
        int ids[STAGE_NUM] = { p->vs, p->fs, p->cs };
        for (int s = 0; s < STAGE_NUM; s++) {
            prog_stages[i][s] = (ids[s] >= 0) ? &stage_out(&job, primary, ids[s])->refl : 0;
        }
    }
    refl_t refl;
    if (!refl_programs(&refl, &job.arena, &job.diag, &job.input, prog_stages)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if (opts->stop_after == STOP_REFLECT) {
        // the bare_yaml reflection with member lists
        out_desc_t d;
        memset(&d, 0, sizeof(d));
        d.inp = &job.input;
        d.refl = &refl;
        d.slangs = opts->slangs;
        d.output_path = STR("out");
        d.module = opts->module;
        d.reflection = true;
        sb_put(&job.dump, out_yaml(&job.arena, &d));
        return finish(&job, SKCC_EXIT_OK);
    }

    // backends
    size_t num_src = (size_t)SLANG_NUM * (size_t)SKCC_MAX(n, 1);
    str_t* sources = ARENA_NEW_N(&job.arena, str_t, num_src);
    const refl_stage_t** stages = ARENA_NEW_N(&job.arena, const refl_stage_t*, num_src);
    memset(sources, 0, sizeof(str_t) * num_src);
    memset(stages, 0, sizeof(void*) * num_src);
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        if (!(opts->slangs & SLANG_BIT(sl))) {
            continue;
        }
        family_t f = slang_family((slang_t)sl);
        for (int i = 0; i < n; i++) {
            stage_out_t* so = stage_out(&job, f, i);
            if (!so->ok) {
                continue;
            }
            const input_snippet_t* s = &job.input.snippets.items[i];
            stages[sl * n + i] = &so->refl;
            ok &= back_gen(&sources[sl * n + i], &job.arena, &job.diag, s->loc, &so->mod, &so->refl, (slang_t)sl, s->opts);
        }
    }
    if (!ok) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    str_t* bytecode = 0;
    if (opts->bytecode) {
        bytecode = ARENA_NEW_N(&job.arena, str_t, num_src);
        str_t tmp_dir = (opts->tmpdir.len > 0) ? opts->tmpdir : fs_dirname(opts->output);
        if (!back_bytecode(bytecode, &job.arena, &job.diag, &job.input, opts->slangs, sources, opts->output, tmp_dir)) {
            return finish(&job, SKCC_EXIT_USER_ERROR);
        }
    }
    if (!write_output(&job, &refl, sources, stages, bytecode)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    return finish(&job, SKCC_EXIT_OK);
}
