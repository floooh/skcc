// LLM maintained
#include "driver/driver.h"
#include "driver/fs.h"
#include "driver/bytecode.h"
#include "out/out.h"
#include "out/clang.h"
#include "out/zig.h"
#include "out/bare.h"
#include "out/yaml.h"
#include <stdio.h>

static const _skcc_src_loc_t no_loc = { _SKCC_DIAG_FILE_SKCC, 0, 0 };

void driver_print_diags(const _skcc_diag_t* d, FILE* fp) {
    _skcc_arena_t tmp;
    _skcc_arena_init(&tmp, 64 * 1024);
    for (int i = 0; i < d->msgs.len; i++) {
        _skcc_str_t s = _skcc_diag_format(d, &d->msgs.items[i], &tmp);
        fprintf(fp, "%.*s\n", _SKCC_STR_ARG(s));
    }
    if (d->num_errors > _SKCC_DIAG_MAX_ERRORS) {
        fprintf(fp, "skcc: too many errors (%d), only the first %d are shown\n", d->num_errors, _SKCC_DIAG_MAX_ERRORS);
    }
    _skcc_arena_free(&tmp);
}

static _skcc_input_read_t read_file(void* user, _skcc_arena_t* a, _skcc_str_t path) {
    (void)user;
    _skcc_input_read_t r = {0};
    r.ok = fs_read_file(a, path, &r.text);
    return r;
}

static int finish(_skcc_job_t* job, int code) {
    driver_print_diags(&job->diag, stderr);
    if (job->dump.len > 0) {
        fwrite(job->dump.buf, 1, (size_t)job->dump.len, stdout);
    }
    if ((code == SKCC_EXIT_OK) && _skcc_diag_has_errors(&job->diag)) {
        code = SKCC_EXIT_USER_ERROR;
    }
    _skcc_job_discard(job);
    return code;
}

// --save-intermediate-spirv: "<output>_<snippet>_<slang>.spv" for each lowered stage
static bool save_spirv(_skcc_job_t* job, const options_t* o) {
    if (!o->save_spirv || (o->output.len == 0) || !job->res.outs) {
        return true;
    }
    for (int f = 0; f < _SKCC_FAMILY_NUM; f++) {
        for (int i = 0; i < job->res.num_snippets; i++) {
            _skcc_stage_out_t* so = _skcc_job_stage_out(job, (_skcc_family_t)f, i);
            if (!so->ok) {
                continue;
            }
            const _skcc_input_snippet_t* s = &job->res.input.snippets.items[i];
            _skcc_spv_words_t words = { 0 };
            _skcc_spv_write(&so->mod, &job->arena, &words);
            for (int sl = 0; sl < _SKCC_SLANG_NUM; sl++) {
                if ((o->slangs & _SKCC_SLANG_BIT(sl)) && (_skcc_slang_family((_skcc_slang_t)sl) == (_skcc_family_t)f)) {
                    _skcc_str_t path = _skcc_str_fmt(&job->arena, "%.*s_%.*s_%s.spv", _SKCC_STR_ARG(o->output), _SKCC_STR_ARG(s->name), _skcc_slang_name((_skcc_slang_t)sl));
                    if (!fs_write_file(path, words.items, sizeof(uint32_t) * (size_t)words.len)) {
                        _skcc_diag_error(&job->diag, no_loc, "can't write file '%s'", path.ptr);
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

static out_desc_t make_out_desc(const _skcc_job_t* job, const options_t* o) {
    out_desc_t d;
    memset(&d, 0, sizeof(d));
    d.inp = &job->res.input;
    d.refl = &job->res.refl;
    d.slangs = o->slangs;
    d.sources = job->res.sources;
    d.stages = job->res.stages;
    d.num_snippets = job->res.num_snippets;
    d.output_path = o->output;
    d.module = o->module;
    d.cmdline = o->cmdline;
    d.no_log_cmdline = o->no_log_cmdline;
    d.genver = o->genver;
    d.reflection = o->reflection;
    d.ifdef = o->ifdef;
    d.impl = (o->format == FORMAT_SOKOL_IMPL);
    return d;
}

static bool write_output(_skcc_job_t* job, const options_t* o, const _skcc_str_t* bytecode) {
    bool bare = (o->format == FORMAT_BARE);
    bool yaml = (o->format == FORMAT_BARE_YAML);
    bool zig = (o->format == FORMAT_SOKOL_ZIG);
    // cli_parse() rejects the formats that are not implemented
    SKCC_ASSERT(bare || yaml || zig || (o->format == FORMAT_SOKOL) || (o->format == FORMAT_SOKOL_IMPL) || (o->format == FORMAT_SOKOL_DECL));
    out_desc_t d = make_out_desc(job, o);
    d.bytecode = bytecode;
    if (bare) {
        return out_bare(&job->arena, &job->diag, &d);
    }
    if (yaml) {
        return out_bare_yaml(&job->arena, &job->diag, &d);
    }
    _skcc_str_t text = zig ? out_zig(&job->arena, &d) : out_clang(&job->arena, &d);
    if (!fs_write_file(o->output, text.ptr, (size_t)text.len)) {
        _skcc_diag_error(&job->diag, no_loc, "can't write file '%.*s'", _SKCC_STR_ARG(o->output));
        return false;
    }
    return true;
}

int driver_run(const options_t* opts) {
    _skcc_job_t job;
    _skcc_job_init(&job);
    job.diag.fmt = opts->errfmt;
    job.desc = (_skcc_job_desc_t){
        .path = opts->input,
        .read_fn = read_file,
        .slangs = opts->slangs,
        .defines = opts->defines.items,
        .num_defines = opts->defines.len,
        .no_opt = opts->no_opt,
        .stop_after = opts->stop_after,
    };

    bool ok = _skcc_job_run(&job);
    ok &= save_spirv(&job, opts);
    if (!ok) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if ((opts->stop_after >= _SKCC_STOP_INPUT) && (opts->stop_after <= _SKCC_STOP_OPT)) {
        return finish(&job, SKCC_EXIT_OK);
    }
    if (opts->stop_after == _SKCC_STOP_REFLECT) {
        // the bare_yaml reflection with member lists
        out_desc_t d;
        memset(&d, 0, sizeof(d));
        d.inp = &job.res.input;
        d.refl = &job.res.refl;
        d.slangs = opts->slangs;
        d.output_path = _SKCC_STR("out");
        d.module = opts->module;
        d.reflection = true;
        _skcc_sb_put(&job.dump, out_yaml(&job.arena, &d));
        return finish(&job, SKCC_EXIT_OK);
    }
    _skcc_str_t* bytecode = 0;
    if (opts->bytecode) {
        size_t num_src = (size_t)_SKCC_SLANG_NUM * (size_t)_SKCC_MAX(job.res.num_snippets, 1);
        bytecode = _SKCC_ARENA_NEW_N(&job.arena, _skcc_str_t, num_src);
        _skcc_str_t tmp_dir = (opts->tmpdir.len > 0) ? opts->tmpdir : _skcc_str_path_dirname(opts->output);
        if (!back_bytecode(bytecode, &job.arena, &job.diag, &job.res.input, opts->slangs, job.res.sources, opts->output, tmp_dir)) {
            return finish(&job, SKCC_EXIT_USER_ERROR);
        }
    }
    if (!write_output(&job, opts, bytecode)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    return finish(&job, SKCC_EXIT_OK);
}
