// LLM maintained
// bare writer (-f bare): one source file per program stage and slang
// (SPIR-V: the binary, no extension; --bytecode: .fxc or .metallib).
#include "out/bare.h"
#include "base/fs.h"

static const char* bare_ext(slang_t s, bool binary) {
    if (binary) {
        return (slang_family(s) == FAMILY_HLSL) ? ".fxc" : (slang_family(s) == FAMILY_MSL) ? ".metallib" : "";
    }
    switch (slang_family(s)) {
        case FAMILY_GLSL: return ".glsl";
        case FAMILY_HLSL: return ".hlsl";
        case FAMILY_MSL: return ".metal";
        case FAMILY_WGSL: return ".wgsl";
        default: return "";
    }
}

str_t out_bare_path(arena_t* a, const out_desc_t* desc, const refl_program_t* p, slang_t sl, stage_t st) {
    static const char* stages[STAGE_NUM] = { "vertex", "fragment", "compute" };
    str_t prefix = out_prefix(a, desc);
    bool binary = out_binary(desc, sl, p->stages[st]->snippet).len > 0;
    return str_fmt(a, "%.*s_%.*s%.*s_%s_%s%s", STR_ARG(desc->output_path), STR_ARG(prefix), STR_ARG(p->name), slang_name(sl), stages[st], bare_ext(sl, binary));
}

bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc) {
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        if (!(desc->slangs & SLANG_BIT(sl))) {
            continue;
        }
        for (int i = 0; i < desc->refl->programs.len; i++) {
            const refl_program_t* p = &desc->refl->programs.items[i];
            for (int s = 0; s < STAGE_NUM; s++) {
                if (!p->stages[s]) {
                    continue;
                }
                str_t src = desc->sources[sl * desc->num_snippets + p->stages[s]->snippet];
                str_t bin = out_binary(desc, (slang_t)sl, p->stages[s]->snippet);
                src = (bin.len > 0) ? bin : src;
                str_t path = out_bare_path(a, desc, p, (slang_t)sl, (stage_t)s);
                if (!fs_write_file(path, src.ptr, (size_t)src.len)) {
                    src_loc_t loc = { DIAG_FILE_SKCC, 0, 0 };
                    diag_error(d, loc, "can't write file '%.*s'", STR_ARG(path));
                    return false;
                }
            }
        }
    }
    return true;
}
