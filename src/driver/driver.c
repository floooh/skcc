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

static const _skcc_src_loc_t no_loc = { .file = _SKCC_DIAG_FILE_SKCC };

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
    return fs_read_file(a, path);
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

// --save-intermediate-spirv: "<output>_<snippet>_<slang>.spv" for each lowered stage;
// called only after a compile without errors, as the main output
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
            _skcc_spv_words_t words = {0};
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

// bytecode: back_bytecode() result or NULL
static out_desc_t make_out_desc(const _skcc_job_t* job, const options_t* o, const _skcc_str_t* bytecode) {
    return (out_desc_t){
        .inp = &job->res.input,
        .refl = &job->res.refl,
        .slangs = o->slangs,
        .sources = job->res.sources,
        .stages = job->res.stages,
        .bytecode = bytecode,
        .num_snippets = job->res.num_snippets,
        .output_path = o->output,
        .module = o->module,
        .cmdline = o->cmdline,
        .no_log_cmdline = o->no_log_cmdline,
        .genver = o->genver,
        .reflection = o->reflection,
        .ifdef = o->ifdef,
        .impl = (o->format == FORMAT_SOKOL_IMPL),
    };
}

static bool write_output(_skcc_job_t* job, const options_t* o, const _skcc_str_t* bytecode) {
    bool bare = (o->format == FORMAT_BARE);
    bool yaml = (o->format == FORMAT_BARE_YAML);
    bool zig = (o->format == FORMAT_SOKOL_ZIG);
    // cli_parse() rejects the formats that are not implemented
    SKCC_ASSERT(bare || yaml || zig || (o->format == FORMAT_SOKOL) || (o->format == FORMAT_SOKOL_IMPL) || (o->format == FORMAT_SOKOL_DECL));
    out_desc_t d = make_out_desc(job, o, bytecode);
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

    // the files (output, intermediate SPIR-V) are written only when the
    // compile has no errors; with --x-stop-after only the SPIR-V files
    if (!_skcc_job_run(&job)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if ((opts->stop_after >= _SKCC_STOP_INPUT) && (opts->stop_after <= _SKCC_STOP_OPT)) {
        return finish(&job, save_spirv(&job, opts) ? SKCC_EXIT_OK : SKCC_EXIT_USER_ERROR);
    }
    if (opts->stop_after == _SKCC_STOP_REFLECT) {
        // the bare_yaml reflection with member lists
        out_desc_t d = {
            .inp = &job.res.input,
            .refl = &job.res.refl,
            .slangs = opts->slangs,
            .output_path = _SKCC_STR("out"),
            .module = opts->module,
            .reflection = true,
        };
        _skcc_sb_put(&job.dump, out_yaml(&job.arena, &d));
        return finish(&job, save_spirv(&job, opts) ? SKCC_EXIT_OK : SKCC_EXIT_USER_ERROR);
    }
    const _skcc_str_t* bytecode = 0;
    if (opts->bytecode) {
        _skcc_str_t tmp_dir = (opts->tmpdir.len > 0) ? opts->tmpdir : _skcc_str_path_dirname(opts->output);
        bytecode_res_t bc = back_bytecode(&job.arena, &job.diag, &job.res.input, opts->slangs, job.res.sources, opts->output, tmp_dir);
        if (!bc.ok) {
            return finish(&job, SKCC_EXIT_USER_ERROR);
        }
        bytecode = bc.bytecode;
    }
    if (!save_spirv(&job, opts)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    if (!write_output(&job, opts, bytecode)) {
        return finish(&job, SKCC_EXIT_USER_ERROR);
    }
    return finish(&job, SKCC_EXIT_OK);
}
