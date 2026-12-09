// LLM maintained
// bare writer (-f bare): one source file per program stage and slang
// (SPIR-V: the binary, no extension; --bytecode: .fxc or .metallib).
#include "out/bare.h"

static const char* bare_ext(_skcc_slang_t s, bool binary) {
    if (binary) {
        return (_skcc_slang_family(s) == _SKCC_FAMILY_HLSL) ? ".fxc" : (_skcc_slang_family(s) == _SKCC_FAMILY_MSL) ? ".metallib" : "";
    }
    switch (_skcc_slang_family(s)) {
        case _SKCC_FAMILY_GLSL: return ".glsl";
        case _SKCC_FAMILY_HLSL: return ".hlsl";
        case _SKCC_FAMILY_MSL: return ".metal";
        case _SKCC_FAMILY_WGSL: return ".wgsl";
        default: return "";
    }
}

_skcc_str_t out_bare_path(_skcc_arena_t* a, const out_desc_t* desc, const _skcc_refl_program_t* p, _skcc_slang_t sl, _skcc_stage_t st) {
    static const char* stages[_SKCC_STAGE_NUM] = { "vertex", "fragment", "compute" };
    _skcc_str_t prefix = out_prefix(a, desc);
    bool binary = out_binary(desc, sl, p->stages[st]->snippet).len > 0;
    return _skcc_str_fmt(a, "%.*s_%.*s%.*s_%s_%s%s", _SKCC_STR_ARG(desc->output_path), _SKCC_STR_ARG(prefix), _SKCC_STR_ARG(p->name), _skcc_slang_name(sl), stages[st], bare_ext(sl, binary));
}

bool out_bare(_skcc_arena_t* a, _skcc_diag_t* d, const out_desc_t* desc) {
    for (int sl = 0; sl < _SKCC_SLANG_NUM; sl++) {
        if (!(desc->slangs & _SKCC_SLANG_BIT(sl))) {
            continue;
        }
        for (int i = 0; i < desc->refl->programs.len; i++) {
            const _skcc_refl_program_t* p = &desc->refl->programs.items[i];
            for (int s = 0; s < _SKCC_STAGE_NUM; s++) {
                if (!p->stages[s]) {
                    continue;
                }
                _skcc_str_t src = desc->sources[sl * desc->num_snippets + p->stages[s]->snippet];
                _skcc_str_t bin = out_binary(desc, (_skcc_slang_t)sl, p->stages[s]->snippet);
                src = (bin.len > 0) ? bin : src;
                _skcc_str_t path = out_bare_path(a, desc, p, (_skcc_slang_t)sl, (_skcc_stage_t)s);
                if (!fs_write_file(path, src.ptr, (size_t)src.len)) {
                    _skcc_src_loc_t loc = { .file = _SKCC_DIAG_FILE_SKCC };
                    _skcc_diag_error(d, loc, "can't write file '%.*s'", _SKCC_STR_ARG(path));
                    return false;
                }
            }
        }
    }
    return true;
}
