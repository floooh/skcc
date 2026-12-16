// LLM maintained
// sokol C header writer (-f sokol, sokol_impl, sokol_decl).
#include "out/clang.h"
#include "out/common.h"
#include <stdarg.h>

typedef out_gen_t gen_t;

#define l out_l
#define l_open OUT_OPEN
#define l_close OUT_CLOSE

// --- declarations ---

static _skcc_str_t basename_of(_skcc_str_t path) {
    int k = path.len;
    while ((k > 0) && (path.ptr[k - 1] != '/') && (path.ptr[k - 1] != '\\')) {
        k--;
    }
    return _skcc_str_sub(path, k, path.len - k);
}

static void gen_prerequisites(gen_t* g) {
    const out_desc_t* d = g->d;
    if (d->reflection) {
        l(g, "#include <string.h>\n");
    }
    l(g, "#if !defined(SOKOL_GFX_INCLUDED)\n");
    _skcc_str_t file = basename_of(d->output_path);
    l(g, "#error \"Please include sokol_gfx.h before %.*s\"\n", _SKCC_STR_ARG(file));
    l(g, "#endif\n");
    l(g, "#if !defined(SOKOL_SHDC_ALIGN)\n");
    l(g, "#if defined(_MSC_VER)\n");
    l(g, "#define SOKOL_SHDC_ALIGN(a) __declspec(align(a))\n");
    l(g, "#else\n");
    l(g, "#define SOKOL_SHDC_ALIGN(a) __attribute__((aligned(a)))\n");
    l(g, "#endif\n");
    l(g, "#endif\n");
    if (d->impl) {
        for (int i = 0; i < d->refl->programs.len; i++) {
            _skcc_str_t pn = d->refl->programs.items[i].name;
            _skcc_str_t m = g->prefix;
            l(g, "const sg_shader_desc* %.*s%.*s_shader_desc(sg_backend backend);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
            if (d->reflection) {
                l(g, "int %.*s%.*s_attr_slot(const char* attr_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "int %.*s%.*s_texture_slot(const char* tex_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "int %.*s%.*s_sampler_slot(const char* smp_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "int %.*s%.*s_uniformblock_slot(const char* ub_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "size_t %.*s%.*s_uniformblock_size(const char* ub_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "int %.*s%.*s_storagebuffer_slot(const char* sbuf_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "int %.*s%.*s_storageimage_slot(const char* simg_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "int %.*s%.*s_uniform_offset(const char* ub_name, const char* u_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
                l(g, "sg_glsl_shader_uniform %.*s%.*s_uniform_desc(const char* ub_name, const char* u_name);\n", _SKCC_STR_ARG(m), _SKCC_STR_ARG(pn));
            }
        }
    }
}

static void gen_consts(gen_t* g) {
    const _skcc_input_t* inp = g->d->inp;
    for (int i = 0; i < inp->consts.len; i++) {
        const _skcc_input_const_t* c = &inp->consts.items[i];
        const char* suffix = (c->type == _SKCC_CONST_TYPE_UINT) ? "u" : "";
        if (c->type == _SKCC_CONST_TYPE_BOOL) {
            l(g, "#define %.*s%.*s (%s)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(c->name), c->value ? "true" : "false");
        } else {
            l(g, "#define %.*s%.*s (%lld%s)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(c->name), (long long)c->value, suffix);
        }
    }
}

static void gen_slot_consts(gen_t* g) {
    const _skcc_refl_t* r = g->d->refl;
    for (int i = 0; i < r->programs.len; i++) {
        const _skcc_refl_program_t* p = &r->programs.items[i];
        if (!p->stages[_SKCC_STAGE_VS]) {
            continue;
        }
        for (int k = 0; k < SKCC_MAX_VERTEX_ATTRIBUTES; k++) {
            const _skcc_refl_attr_t* a = &p->stages[_SKCC_STAGE_VS]->inputs[k];
            if (a->slot >= 0) {
                l(g, "#define ATTR_%.*s%.*s_%.*s (%d)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(p->name), _SKCC_STR_ARG(a->name), a->slot);
            }
        }
    }
    const _skcc_refl_bindings_t* b = &r->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        l(g, "#define UB_%.*s%.*s (%d)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(b->ubs.items[i].name), b->ubs.items[i].slot);
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        l(g, "#define VIEW_%.*s%.*s (%d)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(b->sbufs.items[i].name), b->sbufs.items[i].slot);
    }
    for (int i = 0; i < b->simgs.len; i++) {
        l(g, "#define VIEW_%.*s%.*s (%d)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(b->simgs.items[i].name), b->simgs.items[i].slot);
    }
    for (int i = 0; i < b->textures.len; i++) {
        l(g, "#define VIEW_%.*s%.*s (%d)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(b->textures.items[i].name), b->textures.items[i].slot);
    }
    for (int i = 0; i < b->samplers.len; i++) {
        l(g, "#define SMP_%.*s%.*s (%d)\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(b->samplers.items[i].name), b->samplers.items[i].slot);
    }
}

static void gen_ub_decl(gen_t* g, const _skcc_refl_ub_t* ub) {
    l(g, "#pragma pack(push,1)\n");
    int cur = 0;
    _skcc_str_t sn = out_struct_name(g, ub->name);
    l_open(g, "SOKOL_SHDC_ALIGN(%d) typedef struct %.*s {\n", ub->layout.align, _SKCC_STR_ARG(sn));
    for (int i = 0; i < ub->layout.num_items; i++) {
        const _skcc_refl_type_t* u = &ub->layout.items[i];
        if (u->offset > cur) {
            l(g, "uint8_t _pad_%d[%d];\n", cur, u->offset - cur);
            cur = u->offset;
        }
        const _skcc_input_ctype_t* ct = out_ctype(g, u);
        if (ct) {
            if (u->array_count == 0) {
                l(g, "%.*s %.*s;\n", _SKCC_STR_ARG(ct->c_type), _SKCC_STR_ARG(u->name));
            } else {
                l(g, "%.*s %.*s[%d];\n", _SKCC_STR_ARG(ct->c_type), _SKCC_STR_ARG(u->name), u->array_count);
            }
        } else {
            const char* ut = out_uniform_type(u);
            const char* base = ((u->base == _SKCC_REFL_BASE_INT) ? "int" : "float");
            int n = !ut ? 0 : (u->cols == 4) ? 16 : u->rows;
            if (u->array_count == 0) {
                if (!ut) {
                    l(g, "INVALID_UNIFORM_TYPE;\n");
                } else if (n == 1) {
                    l(g, "%s %.*s;\n", base, _SKCC_STR_ARG(u->name));
                } else {
                    l(g, "%s %.*s[%d];\n", base, _SKCC_STR_ARG(u->name), n);
                }
            } else if (ut && ((n == 4) || (n == 16))) {
                l(g, "%s %.*s[%d][%d];\n", base, _SKCC_STR_ARG(u->name), u->array_count, n);
            } else {
                l(g, "INVALID_UNIFORM_TYPE;\n");
            }
        }
        cur += u->size;
    }
    int r16 = out_roundup(cur, 16);
    if (cur < r16) {
        l(g, "uint8_t _pad_%d[%d];\n", cur, r16 - cur);
    }
    l_close(g, "} %.*s;\n", _SKCC_STR_ARG(sn));
    l(g, "#pragma pack(pop)\n");
}

static void gen_struct_interior(gen_t* g, const _skcc_refl_type_t* st, int pad_to) {
    int cur = 0;
    for (int i = 0; i < st->num_items; i++) {
        const _skcc_refl_type_t* it = &st->items[i];
        if (it->offset > cur) {
            l(g, "uint8_t _pad_%d[%d];\n", cur, it->offset - cur);
            cur = it->offset;
        }
        if (it->base == _SKCC_REFL_BASE_STRUCT) {
            l_open(g, "struct {\n");
            gen_struct_interior(g, it, it->size);
            if (it->array_count == 0) {
                l_close(g, "} %.*s;\n", _SKCC_STR_ARG(it->name));
            } else {
                l_close(g, "} %.*s[%d];\n", _SKCC_STR_ARG(it->name), it->array_count);
            }
        } else if (out_ctype(g, it)) {
            const _skcc_input_ctype_t* ct = out_ctype(g, it);
            if (it->array_count == 0) {
                l(g, "%.*s %.*s;\n", _SKCC_STR_ARG(ct->c_type), _SKCC_STR_ARG(it->name));
            } else {
                l(g, "%.*s %.*s[%d];\n", _SKCC_STR_ARG(ct->c_type), _SKCC_STR_ARG(it->name), it->array_count);
            }
        } else {
            const char* base = 0;
            int n = it->cols * it->rows;
            switch (it->base) {
                case _SKCC_REFL_BASE_BOOL:
                case _SKCC_REFL_BASE_INT: base = "int32_t"; break;
                case _SKCC_REFL_BASE_UINT: base = "uint32_t"; break;
                case _SKCC_REFL_BASE_FLOAT: base = "float"; break;
                case _SKCC_REFL_BASE_INT64: base = "int64_t"; n = 1; break;
                case _SKCC_REFL_BASE_UINT64: base = "uint64_t"; n = 1; break;
                default: break;
            }
            if (!base) {
                l(g, "INVALID_TYPE\n");
            } else if (it->array_count == 0) {
                if (n == 1) {
                    l(g, "%s %.*s;\n", base, _SKCC_STR_ARG(it->name));
                } else {
                    l(g, "%s %.*s[%d];\n", base, _SKCC_STR_ARG(it->name), n);
                }
            } else if (n == 1) {
                l(g, "%s %.*s[%d];\n", base, _SKCC_STR_ARG(it->name), it->array_count);
            } else {
                l(g, "%s %.*s[%d][%d];\n", base, _SKCC_STR_ARG(it->name), it->array_count, n);
            }
        }
        cur += it->size;
    }
    if (cur < pad_to) {
        l(g, "uint8_t _pad_%d[%d];\n", cur, pad_to - cur);
    }
}

static void gen_sbuf_decl(gen_t* g, const _skcc_refl_type_t* st) {
    l(g, "#pragma pack(push,1)\n");
    _skcc_str_t sn = out_struct_name(g, st->struct_name);
    l_open(g, "SOKOL_SHDC_ALIGN(%d) typedef struct %.*s {\n", st->align, _SKCC_STR_ARG(sn));
    gen_struct_interior(g, st, st->size);
    l_close(g, "} %.*s;\n", _SKCC_STR_ARG(sn));
    l(g, "#pragma pack(pop)\n");
}

// --- shader desc functions ---

static void gen_desc_func(gen_t* g, const _skcc_refl_program_t* p) {
    const out_desc_t* d = g->d;
    l_open(g, "%sconst sg_shader_desc* %.*s%.*s_shader_desc(sg_backend backend) {\n", g->func_prefix, _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(p->name));
    for (int si = 0; si < SKCC_SLANG_NUM; si++) {
        skcc_slang_t sl = (skcc_slang_t)si;
        if (!(d->slangs & _SKCC_SLANG_BIT(sl))) {
            continue;
        }
        if (d->ifdef) {
            l(g, "#if defined(%s)\n", out_slang_define(sl));
        }
        l_open(g, "if (backend == %s) {\n", out_backend_name(sl));
        l(g, "static sg_shader_desc desc;\n");
        l(g, "static bool valid;\n");
        l_open(g, "if (!valid) {\n");
        l(g, "valid = true;\n");
        out_gen_desc_fields(g, p, sl);
        l(g, "desc.label = \"%.*s%.*s_shader\";\n", _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(p->name));
        l_close(g, "}\n");
        l(g, "return &desc;\n");
        l_close(g, "}\n");
        if (d->ifdef) {
            l(g, "#endif /* %s */\n", out_slang_define(sl));
        }
    }
    l(g, "return 0;\n");
    l_close(g, "}\n");
}

// --- reflection functions ---

static void refl_func_begin(gen_t* g, const char* ret, _skcc_str_t prog, const char* fn, const char* params, const char* voids) {
    l_open(g, "%s%s %.*s%.*s_%s(%s) {\n", g->func_prefix, ret, _SKCC_STR_ARG(g->prefix), _SKCC_STR_ARG(prog), fn, params);
    l(g, "%s\n", voids);
}

static void refl_case(gen_t* g, const char* var, _skcc_str_t name, const char* ret_fmt, ...) {
    l_open(g, "if (0 == strcmp(%s, \"%.*s\")) {\n", var, _SKCC_STR_ARG(name));
    for (int i = 0; i < g->indent; i++) {
        _skcc_sb_putc(&g->sb, ' ');
    }
    _skcc_sb_puts(&g->sb, "return ");
    va_list args;
    va_start(args, ret_fmt);
    _skcc_sb_vprintf(&g->sb, ret_fmt, args);
    va_end(args);
    _skcc_sb_puts(&g->sb, ";\n");
    l_close(g, "}\n");
}

static void gen_refl_funcs(gen_t* g, const _skcc_refl_program_t* p) {
    const _skcc_refl_bindings_t* b = &p->bindings;
    refl_func_begin(g, "int", p->name, "attr_slot", "const char* attr_name", "(void)attr_name;");
    if (p->stages[_SKCC_STAGE_VS]) {
        for (int k = 0; k < SKCC_MAX_VERTEX_ATTRIBUTES; k++) {
            const _skcc_refl_attr_t* a = &p->stages[_SKCC_STAGE_VS]->inputs[k];
            if (a->slot >= 0) {
                refl_case(g, "attr_name", a->name, "%d", a->slot);
            }
        }
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "texture_slot", "const char* tex_name", "(void)tex_name;");
    for (int i = 0; i < b->textures.len; i++) {
        refl_case(g, "tex_name", b->textures.items[i].name, "%d", b->textures.items[i].slot);
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "sampler_slot", "const char* smp_name", "(void)smp_name;");
    for (int i = 0; i < b->samplers.len; i++) {
        refl_case(g, "smp_name", b->samplers.items[i].name, "%d", b->samplers.items[i].slot);
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "uniformblock_slot", "const char* ub_name", "(void)ub_name;");
    for (int i = 0; i < b->ubs.len; i++) {
        refl_case(g, "ub_name", b->ubs.items[i].name, "%d", b->ubs.items[i].slot);
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "size_t", p->name, "uniformblock_size", "const char* ub_name", "(void)ub_name;");
    for (int i = 0; i < b->ubs.len; i++) {
        _skcc_str_t sn = out_struct_name(g, b->ubs.items[i].name);
        refl_case(g, "ub_name", b->ubs.items[i].name, "sizeof(%.*s)", _SKCC_STR_ARG(sn));
    }
    l(g, "return 0;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "uniform_offset", "const char* ub_name, const char* u_name", "(void)ub_name; (void)u_name;");
    for (int i = 0; i < b->ubs.len; i++) {
        const _skcc_refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (0 == strcmp(ub_name, \"%.*s\")) {\n", _SKCC_STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            refl_case(g, "u_name", ub->layout.items[u].name, "%d", ub->layout.items[u].offset);
        }
        l_close(g, "}\n");
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "sg_glsl_shader_uniform", p->name, "uniform_desc", "const char* ub_name, const char* u_name", "(void)ub_name; (void)u_name;");
    l(g, "#if defined(__cplusplus)\n");
    l(g, "sg_glsl_shader_uniform res = {};\n");
    l(g, "#else\n");
    l(g, "sg_glsl_shader_uniform res = {0};\n");
    l(g, "#endif\n");
    for (int i = 0; i < b->ubs.len; i++) {
        const _skcc_refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (0 == strcmp(ub_name, \"%.*s\")) {\n", _SKCC_STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            const _skcc_refl_type_t* it = &ub->layout.items[u];
            const char* ut = out_uniform_type(it);
            l_open(g, "if (0 == strcmp(u_name, \"%.*s\")) {\n", _SKCC_STR_ARG(it->name));
            l(g, "res.type = %s;\n", ut ? ut : "INVALID");
            l(g, "res.array_count = %d;\n", it->array_count);
            l(g, "res.glsl_name = \"%.*s\";\n", _SKCC_STR_ARG(it->name));
            l(g, "return res;\n");
            l_close(g, "}\n");
        }
        l_close(g, "}\n");
    }
    l(g, "return res;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "storagebuffer_slot", "const char* sbuf_name", "(void)sbuf_name;");
    for (int i = 0; i < b->sbufs.len; i++) {
        refl_case(g, "sbuf_name", b->sbufs.items[i].name, "%d", b->sbufs.items[i].slot);
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "storageimage_slot", "const char* simg_name", "(void)simg_name;");
    for (int i = 0; i < b->simgs.len; i++) {
        refl_case(g, "simg_name", b->simgs.items[i].name, "%d", b->simgs.items[i].slot);
    }
    l(g, "return -1;\n");
    l_close(g, "}\n");
}

_skcc_str_t out_clang(_skcc_arena_t* a, const out_desc_t* desc) {
    gen_t g;
    out_gen_init(&g, a, desc, OUT_LANG_C);
    g.func_prefix = desc->impl ? "" : "static inline ";

    l(&g, "#pragma once\n");
    for (int i = 0; i < desc->inp->headers.len; i++) {
        l(&g, "%.*s\n", _SKCC_STR_ARG(desc->inp->headers.items[i]));
    }
    out_gen_header(&g);
    gen_prerequisites(&g);
    gen_consts(&g);
    gen_slot_consts(&g);
    for (int i = 0; i < desc->refl->bindings.ubs.len; i++) {
        gen_ub_decl(&g, &desc->refl->bindings.ubs.items[i]);
    }
    for (int i = 0; i < desc->refl->sbuf_structs.len; i++) {
        gen_sbuf_decl(&g, &desc->refl->sbuf_structs.items[i]);
    }
    if (desc->impl) {
        l(&g, "#if defined(SOKOL_SHDC_IMPL)\n");
    }
    out_gen_shader_arrays(&g);
    for (int i = 0; i < desc->refl->programs.len; i++) {
        gen_desc_func(&g, &desc->refl->programs.items[i]);
    }
    if (desc->reflection) {
        for (int i = 0; i < desc->refl->programs.len; i++) {
            gen_refl_funcs(&g, &desc->refl->programs.items[i]);
        }
    }
    if (desc->impl) {
        l(&g, "#endif // SOKOL_SHDC_IMPL");
    }
    return _skcc_sb_str(&g.sb);
}

// unity build: the line writer macros are local to this file
#undef l
#undef l_open
#undef l_close
