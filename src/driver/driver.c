// LLM maintained
#include "driver/driver.h"
#include "front/input.h"
#include "front/lex.h"
#include "front/pp.h"
#include "front/parse.h"
#include "front/sema.h"
#include "spirv/lower.h"
#include "base/fs.h"
#include <stdio.h>

typedef struct {
    const options_t* opts;
    arena_t arena;
    diag_t diag;
    input_t input;
    strbuf_t dump;
} job_t;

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

// run lex and pp for one stage snippet and family
static bool run_front(job_t* job, int snippet, family_t family) {
    const options_t* o = job->opts;
    input_source_t src;
    input_assemble(&job->input, snippet, family, o->defines.items, o->defines.len, &job->arena, &src);
    token_arr_t raw = { 0 };
    if (!lex_run(&job->arena, &job->diag, src.text, src.line_locs.items, src.line_locs.len, &raw)) {
        return false;
    }
    const input_snippet_t* s = &job->input.snippets.items[snippet];
    if (o->stop_after == STOP_LEX) {
        sb_printf(&job->dump, "// %s %.*s (%s)\n", snippet_kind_name(s->kind), STR_ARG(s->name), family_name(family));
        lex_dump(&raw, &job->dump);
        return true;
    }
    token_arr_t toks = { 0 };
    if (!pp_run(&job->arena, &job->diag, &raw, &toks)) {
        return false;
    }
    if (o->stop_after == STOP_PP) {
        sb_printf(&job->dump, "// %s %.*s (%s)\n", snippet_kind_name(s->kind), STR_ARG(s->name), family_name(family));
        lex_dump_text(&toks, &job->dump);
        return true;
    }
    lex_classify_keywords(&toks);
    int num_errors = job->diag.num_errors;
    ast_node_t* root = parse_run(&job->arena, &job->diag, &toks);
    if (job->diag.num_errors > num_errors) {
        return false;
    }
    if (o->stop_after == STOP_PARSE) {
        sb_printf(&job->dump, "// %s %.*s (%s)\n", snippet_kind_name(s->kind), STR_ARG(s->name), family_name(family));
        ast_dump(root, &job->dump);
        return true;
    }
    stage_t stage = (s->kind == SNIPPET_VS) ? STAGE_VS : (s->kind == SNIPPET_FS) ? STAGE_FS : STAGE_CS;
    sema_t sema;
    if (!sema_run(&sema, &job->arena, &job->diag, root, stage)) {
        return false;
    }
    if (o->stop_after == STOP_SEMA) {
        sb_printf(&job->dump, "// %s %.*s (%s)\n", snippet_kind_name(s->kind), STR_ARG(s->name), family_name(family));
        sema_dump(&sema, &job->dump);
        return true;
    }
    spv_module_t mod;
    if (!lower_run(&sema, &job->arena, &job->diag, &mod)) {
        return false;
    }
    if (o->save_spirv && (o->output.len > 0)) {
        spv_words_t words = { 0 };
        spv_write(&mod, &job->arena, &words);
        for (int sl = 0; sl < SLANG_NUM; sl++) {
            if ((o->slangs & SLANG_BIT(sl)) && (slang_family((slang_t)sl) == family)) {
                str_t path = str_fmt(&job->arena, "%.*s_%.*s_%s.spv", STR_ARG(o->output), STR_ARG(s->name), slang_name((slang_t)sl));
                if (!fs_write_file(path, words.items, sizeof(uint32_t) * (size_t)words.len)) {
                    src_loc_t loc = { DIAG_FILE_SKCC, 0, 0 };
                    diag_error(&job->diag, loc, "can't write file '%s'", path.ptr);
                    return false;
                }
            }
        }
    }
    if (o->stop_after == STOP_LOWER) {
        sb_printf(&job->dump, "// %s %.*s (%s)\n", snippet_kind_name(s->kind), STR_ARG(s->name), family_name(family));
        spv_dump(&mod, &job->dump);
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
    if (opts->bytecode) {
        src_loc_t loc = { DIAG_FILE_SKCC, 0, 0 };
        diag_warning(&job.diag, loc, "bytecode output (-b) is not supported, writing source code");
    }

    // stage snippets used by programs, each once
    ARR(int) stages = { 0 };
    for (int i = 0; i < job.input.programs.len; i++) {
        const input_program_t* p = &job.input.programs.items[i];
        int ids[3] = { p->vs, p->fs, p->cs };
        for (int k = 0; k < 3; k++) {
            if (ids[k] < 0) {
                continue;
            }
            bool found = false;
            for (int j = 0; j < stages.len; j++) {
                found |= (stages.items[j] == ids[k]);
            }
            if (!found) {
                arr_push(&job.arena, &stages, ids[k]);
            }
        }
    }
    // families of the selected targets
    bool families[FAMILY_NUM] = { false };
    for (int s = 0; s < SLANG_NUM; s++) {
        if (opts->slangs & SLANG_BIT(s)) {
            families[slang_family((slang_t)s)] = true;
        }
    }
    bool ok = true;
    for (int f = 0; f < FAMILY_NUM; f++) {
        if (!families[f]) {
            continue;
        }
        for (int i = 0; i < stages.len; i++) {
            ok &= run_front(&job, stages.items[i], (family_t)f);
        }
    }
    if (!ok) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if ((opts->stop_after == STOP_LEX) || (opts->stop_after == STOP_PP) || (opts->stop_after == STOP_PARSE) || (opts->stop_after == STOP_SEMA) ||
        (opts->stop_after == STOP_LOWER)) {
        return finish(&job, SKCC_EXIT_OK);
    }
    fprintf(stderr, "skcc: phases after 'lower' are not implemented yet (milestone 3)\n");
    return finish(&job, SKCC_EXIT_INTERNAL_ERROR);
}
