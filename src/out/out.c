// LLM maintained
// shared parts of the output writers.
#include "out/out.h"
#include <string.h>

_skcc_str_t out_prefix(_skcc_arena_t* a, const out_desc_t* desc) {
    // --module wins over the @module tag (as sokol-shdc)
    _skcc_str_t mod = (desc->module.len > 0) ? desc->module : desc->inp->module;
    return (mod.len > 0) ? _skcc_str_fmt(a, "%.*s_", _SKCC_STR_ARG(mod)) : _SKCC_STR("");
}

// text listing of a SPIR-V binary
static _skcc_str_t spirv_listing(_skcc_arena_t* a, _skcc_str_t bin) {
    _skcc_spv_module_t m;
    _skcc_strbuf_t err, sb;
    _skcc_sb_init(&err, a);
    _skcc_sb_init(&sb, a);
    if (!_skcc_spv_read(&m, a, (const uint32_t*)bin.ptr, bin.len / 4, &err)) {
        return _skcc_sb_str(&err);
    }
    _skcc_spv_dump(&m, &sb);
    return _skcc_sb_str(&sb);
}

_skcc_str_t out_binary(const out_desc_t* desc, _skcc_slang_t sl, int snippet) {
    int i = (int)sl * desc->num_snippets + snippet;
    if (_skcc_slang_family(sl) == _SKCC_FAMILY_SPIRV) {
        // no sources: the reflection dump (--x-stop-after reflect)
        return desc->sources ? desc->sources[i] : _SKCC_STR("");
    }
    return desc->bytecode ? desc->bytecode[i] : _SKCC_STR("");
}

out_shaders_t out_shaders(_skcc_arena_t* a, const out_desc_t* desc) {
    out_shaders_t res = {0};
    for (int sl = 0; sl < _SKCC_SLANG_NUM; sl++) {
        if (!(desc->slangs & _SKCC_SLANG_BIT(sl))) {
            continue;
        }
        bool spirv = _skcc_slang_family((_skcc_slang_t)sl) == _SKCC_FAMILY_SPIRV;
        for (int sn = 0; sn < desc->inp->snippets.len; sn++) {
            const _skcc_input_snippet_t* s = &desc->inp->snippets.items[sn];
            if (!_skcc_job_is_stage_snippet(s)) {
                continue;
            }
            _skcc_str_t src = desc->sources[sl * desc->num_snippets + sn];
            _skcc_str_t bin = out_binary(desc, (_skcc_slang_t)sl, sn);
            out_shader_t sh = {
                .slang = (_skcc_slang_t)sl,
                .snippet = s->name,
                .kind = (bin.len > 0) ? "bytecode" : "source",
                .text = src,
                .data = bin,
            };
            if (spirv) {
                sh.text = spirv_listing(a, src);
            } else if (bin.len == 0) {
                char* data = _SKCC_ARENA_NEW_N(a, char, src.len + 1);
                memcpy(data, src.ptr, (size_t)src.len);
                data[src.len] = 0;
                sh.data = (_skcc_str_t){ .ptr = data, .len = src.len + 1 };
            }
            _skcc_arr_push(a, &res, sh);
        }
    }
    return res;
}

void out_bytes(_skcc_strbuf_t* sb, _skcc_str_t data) {
    for (int k = 0; k < data.len; k++) {
        if ((k & 15) == 0) {
            _skcc_sb_puts(sb, "    ");
        }
        _skcc_sb_printf(sb, "0x%02x,", (unsigned char)data.ptr[k]);
        if ((k & 15) == 15) {
            _skcc_sb_putc(sb, '\n');
        }
    }
}

bool out_next_line(_skcc_str_t* rest, _skcc_str_t* line) {
    if (rest->len == 0) {
        return false;
    }
    int n = 0;
    while ((n < rest->len) && (rest->ptr[n] != '\n')) {
        n++;
    }
    *line = (_skcc_str_t){ .ptr = rest->ptr, .len = n };
    int skip = (n < rest->len) ? (n + 1) : n;
    rest->ptr += skip;
    rest->len -= skip;
    return true;
}

_skcc_str_t out_ub_inst_name(const out_desc_t* desc, const _skcc_refl_program_t* p, const _skcc_refl_ub_t* ub, _skcc_slang_t sl) {
    return _skcc_ub_inst_name(desc->stages, desc->num_snippets, p, ub, sl);
}
