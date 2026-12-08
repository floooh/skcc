// LLM maintained
// shared parts of the output writers.
#include "out/out.h"
#include <string.h>

str_t out_prefix(arena_t* a, const out_desc_t* desc) {
    // --module wins over the @module tag (as sokol-shdc)
    str_t mod = (desc->module.len > 0) ? desc->module : desc->inp->module;
    return (mod.len > 0) ? str_fmt(a, "%.*s_", STR_ARG(mod)) : STR("");
}

static bool is_stage_snippet(const input_snippet_t* s) {
    return (s->kind == SNIPPET_VS) || (s->kind == SNIPPET_FS) || (s->kind == SNIPPET_CS);
}

// text listing of a SPIR-V binary
static str_t spirv_listing(arena_t* a, str_t bin) {
    spv_module_t m;
    strbuf_t err, sb;
    sb_init(&err, a);
    sb_init(&sb, a);
    if (!spv_read(&m, a, (const uint32_t*)bin.ptr, bin.len / 4, &err)) {
        return sb_str(&err);
    }
    spv_dump(&m, &sb);
    return sb_str(&sb);
}

str_t out_binary(const out_desc_t* desc, slang_t sl, int snippet) {
    int i = (int)sl * desc->num_snippets + snippet;
    if (slang_family(sl) == FAMILY_SPIRV) {
        // no sources: the reflection dump (--x-stop-after reflect)
        return desc->sources ? desc->sources[i] : STR("");
    }
    return desc->bytecode ? desc->bytecode[i] : STR("");
}

out_shaders_t out_shaders(arena_t* a, const out_desc_t* desc) {
    out_shaders_t res = { 0 };
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        if (!(desc->slangs & SLANG_BIT(sl))) {
            continue;
        }
        bool spirv = slang_family((slang_t)sl) == FAMILY_SPIRV;
        for (int sn = 0; sn < desc->inp->snippets.len; sn++) {
            const input_snippet_t* s = &desc->inp->snippets.items[sn];
            if (!is_stage_snippet(s)) {
                continue;
            }
            str_t src = desc->sources[sl * desc->num_snippets + sn];
            str_t bin = out_binary(desc, (slang_t)sl, sn);
            out_shader_t sh = { (slang_t)sl, s->name, (bin.len > 0) ? "bytecode" : "source", src, bin };
            if (spirv) {
                sh.text = spirv_listing(a, src);
            } else if (bin.len == 0) {
                char* data = ARENA_NEW_N(a, char, src.len + 1);
                memcpy(data, src.ptr, (size_t)src.len);
                data[src.len] = 0;
                sh.data = (str_t){ data, src.len + 1 };
            }
            arr_push(a, &res, sh);
        }
    }
    return res;
}

void out_bytes(strbuf_t* sb, str_t data) {
    for (int k = 0; k < data.len; k++) {
        if ((k & 15) == 0) {
            sb_puts(sb, "    ");
        }
        sb_printf(sb, "0x%02x,", (unsigned char)data.ptr[k]);
        if ((k & 15) == 15) {
            sb_putc(sb, '\n');
        }
    }
}

bool out_next_line(str_t* rest, str_t* line) {
    if (rest->len == 0) {
        return false;
    }
    int n = 0;
    while ((n < rest->len) && (rest->ptr[n] != '\n')) {
        n++;
    }
    *line = (str_t){ rest->ptr, n };
    int skip = (n < rest->len) ? (n + 1) : n;
    rest->ptr += skip;
    rest->len -= skip;
    return true;
}

const char* out_hlsl_target(slang_t s, stage_t st) {
    static const char* t4[STAGE_NUM] = { "vs_4_0", "ps_4_0", "cs_4_0" };
    static const char* t5[STAGE_NUM] = { "vs_5_0", "ps_5_0", "cs_5_0" };
    return (s == SLANG_HLSL4) ? t4[st] : (s == SLANG_HLSL5) ? t5[st] : 0;
}

const char* out_entry_name(slang_t s) {
    return (slang_family(s) == FAMILY_MSL) ? "main0" : "main";
}

str_t out_ub_inst_name(const out_desc_t* desc, const refl_program_t* p, const refl_ub_t* ub, slang_t sl) {
    const refl_stage_t* st = p->stages[ub->stage];
    if (st && desc->stages) {
        const refl_stage_t* own = desc->stages[(int)sl * desc->num_snippets + st->snippet];
        st = own ? own : st;
    }
    for (int i = 0; st && (i < st->bindings.ubs.len); i++) {
        if (str_eq(st->bindings.ubs.items[i].name, ub->name)) {
            return st->bindings.ubs.items[i].inst_name;
        }
    }
    return ub->inst_name;
}

int out_view_slot(const refl_bindings_t* b, str_t tex_name) {
    for (int i = 0; i < b->textures.len; i++) {
        if (str_eq(b->textures.items[i].name, tex_name)) {
            return b->textures.items[i].slot;
        }
    }
    return -1;
}

int out_sampler_slot(const refl_bindings_t* b, str_t smp_name) {
    for (int i = 0; i < b->samplers.len; i++) {
        if (str_eq(b->samplers.items[i].name, smp_name)) {
            return b->samplers.items[i].slot;
        }
    }
    return -1;
}
