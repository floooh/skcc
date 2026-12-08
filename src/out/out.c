// LLM maintained
#include "out/out.h"
#include "base/fs.h"
#include <stdarg.h>
#include <string.h>

typedef struct {
    arena_t* a;
    const out_desc_t* d;
    strbuf_t sb;
    int indent;
    str_t mod;          // "<module>_" or ""
    const char* func_prefix;
} gen_t;

static void l(gen_t* g, const char* fmt, ...) {
    for (int i = 0; i < g->indent; i++) {
        sb_putc(&g->sb, ' ');
    }
    va_list args;
    va_start(args, fmt);
    sb_vprintf(&g->sb, fmt, args);
    va_end(args);
}

#define l_open(g, ...) do { l(g, __VA_ARGS__); (g)->indent += 4; } while (0)
#define l_close(g, ...) do { (g)->indent -= 4; l(g, __VA_ARGS__); } while (0)

static int roundup(int v, int r) {
    return (v + (r - 1)) & ~(r - 1);
}

static const char* slang_define(slang_t s) {
    switch (s) {
        case SLANG_GLSL410:
        case SLANG_GLSL430: return "SOKOL_GLCORE";
        case SLANG_GLSL300ES:
        case SLANG_GLSL310ES: return "SOKOL_GLES3";
        case SLANG_HLSL4:
        case SLANG_HLSL5: return "SOKOL_D3D11";
        case SLANG_METAL_MACOS:
        case SLANG_METAL_IOS:
        case SLANG_METAL_SIM: return "SOKOL_METAL";
        case SLANG_WGSL: return "SOKOL_WGPU";
        case SLANG_SPIRV_VK: return "SOKOL_VULKAN";
        default: return "<INVALID>";
    }
}

static const char* backend_name(slang_t s) {
    switch (s) {
        case SLANG_GLSL410:
        case SLANG_GLSL430: return "SG_BACKEND_GLCORE";
        case SLANG_GLSL300ES:
        case SLANG_GLSL310ES: return "SG_BACKEND_GLES3";
        case SLANG_HLSL4:
        case SLANG_HLSL5: return "SG_BACKEND_D3D11";
        case SLANG_METAL_MACOS: return "SG_BACKEND_METAL_MACOS";
        case SLANG_METAL_IOS: return "SG_BACKEND_METAL_IOS";
        case SLANG_METAL_SIM: return "SG_BACKEND_METAL_SIMULATOR";
        case SLANG_WGSL: return "SG_BACKEND_WGPU";
        case SLANG_SPIRV_VK: return "SG_BACKEND_VULKAN";
        default: return "<INVALID>";
    }
}

static const char* hlsl_target(slang_t s, stage_t st) {
    static const char* t4[STAGE_NUM] = { "vs_4_0", "ps_4_0", "cs_4_0" };
    static const char* t5[STAGE_NUM] = { "vs_5_0", "ps_5_0", "cs_5_0" };
    return (s == SLANG_HLSL4) ? t4[st] : (s == SLANG_HLSL5) ? t5[st] : 0;
}

static const char* stage_name(stage_t s) {
    static const char* names[STAGE_NUM] = { "SG_SHADERSTAGE_VERTEX", "SG_SHADERSTAGE_FRAGMENT", "SG_SHADERSTAGE_COMPUTE" };
    return names[s];
}

static const char* sample_type_c(sample_type_t t) {
    switch (t) {
        case SAMPLE_TYPE_FLOAT: return "SG_IMAGESAMPLETYPE_FLOAT";
        case SAMPLE_TYPE_DEPTH: return "SG_IMAGESAMPLETYPE_DEPTH";
        case SAMPLE_TYPE_SINT: return "SG_IMAGESAMPLETYPE_SINT";
        case SAMPLE_TYPE_UINT: return "SG_IMAGESAMPLETYPE_UINT";
        case SAMPLE_TYPE_UNFILTERABLE_FLOAT: return "SG_IMAGESAMPLETYPE_UNFILTERABLE_FLOAT";
        default: return "INVALID";
    }
}

static const char* sampler_type_c(sampler_type_t t) {
    switch (t) {
        case SAMPLER_TYPE_FILTERING: return "SG_SAMPLERTYPE_FILTERING";
        case SAMPLER_TYPE_COMPARISON: return "SG_SAMPLERTYPE_COMPARISON";
        case SAMPLER_TYPE_NONFILTERING: return "SG_SAMPLERTYPE_NONFILTERING";
        default: return "INVALID";
    }
}

static const char* attr_base_type(refl_base_t b) {
    switch (b) {
        case REFL_BASE_FLOAT: return "SG_SHADERATTRBASETYPE_FLOAT";
        case REFL_BASE_INT: return "SG_SHADERATTRBASETYPE_SINT";
        case REFL_BASE_UINT: return "SG_SHADERATTRBASETYPE_UINT";
        default: return "INVALID";
    }
}

// sokol-shdc uniform type: float, float2..4, int, int2..4, mat4 (else NULL)
static const char* uniform_type(const refl_type_t* t) {
    static const char* floats[4] = { "SG_UNIFORMTYPE_FLOAT", "SG_UNIFORMTYPE_FLOAT2", "SG_UNIFORMTYPE_FLOAT3", "SG_UNIFORMTYPE_FLOAT4" };
    static const char* ints[4] = { "SG_UNIFORMTYPE_INT", "SG_UNIFORMTYPE_INT2", "SG_UNIFORMTYPE_INT3", "SG_UNIFORMTYPE_INT4" };
    if ((t->rows < 1) || (t->rows > 4)) {
        return 0;
    }
    if ((t->base == REFL_BASE_FLOAT) && (t->cols == 1)) {
        return floats[t->rows - 1];
    }
    if ((t->base == REFL_BASE_INT) && (t->cols == 1)) {
        return ints[t->rows - 1];
    }
    if ((t->base == REFL_BASE_FLOAT) && (t->cols == 4) && (t->rows == 4)) {
        return "SG_UNIFORMTYPE_MAT4";
    }
    return 0;
}

static const char* flattened_type(const refl_type_t* t) {
    if ((t->base == REFL_BASE_FLOAT) && ((t->cols == 1) || ((t->cols == 4) && (t->rows == 4)))) {
        return "SG_UNIFORMTYPE_FLOAT4";
    }
    if ((t->base == REFL_BASE_INT) && (t->cols == 1)) {
        return "SG_UNIFORMTYPE_INT4";
    }
    return "INVALID";
}

static const char* entry_name(slang_t s) {
    return ((s == SLANG_METAL_MACOS) || (s == SLANG_METAL_IOS) || (s == SLANG_METAL_SIM)) ? "main0" : "main";
}

static bool is_glsl(slang_t s) {
    return slang_family(s) == FAMILY_GLSL;
}

static bool is_hlsl(slang_t s) {
    return slang_family(s) == FAMILY_HLSL;
}

static bool is_msl(slang_t s) {
    return slang_family(s) == FAMILY_MSL;
}

static bool is_wgsl(slang_t s) {
    return slang_family(s) == FAMILY_WGSL;
}

static bool is_spirv(slang_t s) {
    return slang_family(s) == FAMILY_SPIRV;
}

static const char* bool_str(bool b) {
    return b ? "true" : "false";
}

// @ctype mapping of a GLSL type name, or NULL
static const input_ctype_t* ctype(gen_t* g, const refl_type_t* t) {
    const char* gt = refl_type_glsl(t);
    for (int i = 0; i < g->d->inp->ctypes.len; i++) {
        if (str_eq_cstr(g->d->inp->ctypes.items[i].glsl_type, gt)) {
            return &g->d->inp->ctypes.items[i];
        }
    }
    return 0;
}

static str_t struct_name(gen_t* g, str_t name) {
    return str_fmt(g->a, "%.*s%.*s_t", STR_ARG(g->mod), STR_ARG(name));
}

// --- comment header ---

// comment block line, empty lines without indentation
static void cbl(gen_t* g, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    str_t s = str_vfmt(g->a, fmt, args);
    va_end(args);
    if (!str_eq_cstr(s, "\n")) {
        for (int i = 0; i < g->indent + 4; i++) {
            sb_putc(&g->sb, ' ');
        }
    }
    sb_put(&g->sb, s);
}

static void gen_header(gen_t* g) {
    const out_desc_t* d = g->d;
    const refl_t* r = d->refl;
    l(g, "/*\n");
    cbl(g, "#version:%d# (machine generated, don't edit!)\n", d->genver);
    cbl(g, "\n");
    cbl(g, "Generated by skcc (sokol-shdc compatible)\n");
    cbl(g, "\n");
    if (!d->no_log_cmdline) {
        cbl(g, "Cmdline:\n");
        g->indent += 4;
        cbl(g, "%.*s\n", STR_ARG(d->cmdline));
        g->indent -= 4;
        cbl(g, "\n");
    }
    cbl(g, "Overview:\n");
    cbl(g, "=========\n");
    for (int i = 0; i < r->programs.len; i++) {
        const refl_program_t* p = &r->programs.items[i];
        cbl(g, "Shader program: '%.*s':\n", STR_ARG(p->name));
        g->indent += 4;
        cbl(g, "Get shader desc: %.*s%.*s_shader_desc(sg_query_backend());\n", STR_ARG(g->mod), STR_ARG(p->name));
        static const char* kinds[STAGE_NUM] = { "Vertex", "Fragment", "Compute" };
        for (int s = 0; s < STAGE_NUM; s++) {
            if (p->stages[s]) {
                cbl(g, "%s Shader: %.*s\n", kinds[s], STR_ARG(p->stages[s]->snippet_name));
            }
        }
        if (p->stages[STAGE_VS]) {
            cbl(g, "Attributes:\n");
            g->indent += 4;
            for (int k = 0; k < REFL_MAX_ATTRS; k++) {
                const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
                if (a->slot >= 0) {
                    cbl(g, "ATTR_%.*s%.*s_%.*s => %d\n", STR_ARG(g->mod), STR_ARG(p->name), STR_ARG(a->name), a->slot);
                }
            }
            g->indent -= 4;
        }
        g->indent -= 4;
    }
    cbl(g, "Bindings:\n");
    g->indent += 4;
    const refl_bindings_t* b = &r->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* ub = &b->ubs.items[i];
        cbl(g, "Uniform block '%.*s':\n", STR_ARG(ub->name));
        g->indent += 4;
        cbl(g, "C struct: %.*s\n", STR_ARG(struct_name(g, ub->name)));
        cbl(g, "Bind slot: UB_%.*s%.*s => %d\n", STR_ARG(g->mod), STR_ARG(ub->name), ub->slot);
        g->indent -= 4;
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        const refl_sbuf_t* sb = &b->sbufs.items[i];
        cbl(g, "Storage buffer '%.*s':\n", STR_ARG(sb->name));
        g->indent += 4;
        str_t item = (sb->layout.num_items > 0) ? sb->layout.items[0].struct_name : STR("");
        cbl(g, "C struct: %.*s\n", STR_ARG(struct_name(g, item)));
        cbl(g, "Bind slot: VIEW_%.*s%.*s => %d\n", STR_ARG(g->mod), STR_ARG(sb->name), sb->slot);
        cbl(g, "Readonly: %s\n", bool_str(sb->readonly));
        g->indent -= 4;
    }
    for (int i = 0; i < b->simgs.len; i++) {
        const refl_simg_t* si = &b->simgs.items[i];
        cbl(g, "Storage image '%.*s':\n", STR_ARG(si->name));
        g->indent += 4;
        const char* pf = refl_pixel_format_name(si->format);
        cbl(g, "Bind slot: VIEW_%.*s%.*s => %d\n", STR_ARG(g->mod), STR_ARG(si->name), si->slot);
        cbl(g, "Image type: %s\n", refl_image_type_name(si->type));
        cbl(g, "Access format: %s\n", pf ? pf : "INVALID");
        cbl(g, "Writeonly: %s\n", bool_str(si->writeonly));
        g->indent -= 4;
    }
    for (int i = 0; i < b->textures.len; i++) {
        const refl_texture_t* t = &b->textures.items[i];
        cbl(g, "Texture '%.*s':\n", STR_ARG(t->name));
        g->indent += 4;
        cbl(g, "Image type: %s\n", refl_image_type_name(t->type));
        cbl(g, "Sample type: %s\n", sample_type_c(t->sample_type));
        cbl(g, "Multisampled: %s\n", bool_str(t->multisampled));
        cbl(g, "Bind slot: VIEW_%.*s%.*s => %d\n", STR_ARG(g->mod), STR_ARG(t->name), t->slot);
        g->indent -= 4;
    }
    for (int i = 0; i < b->samplers.len; i++) {
        const refl_sampler_t* s = &b->samplers.items[i];
        cbl(g, "Sampler '%.*s':\n", STR_ARG(s->name));
        g->indent += 4;
        cbl(g, "Type: %s\n", sampler_type_c(s->type));
        cbl(g, "Bind slot: SMP_%.*s%.*s => %d\n", STR_ARG(g->mod), STR_ARG(s->name), s->slot);
        g->indent -= 4;
    }
    g->indent -= 4;
    l(g, "*/\n");
}

// --- declarations ---

static str_t basename_of(str_t path) {
    int k = path.len;
    while ((k > 0) && (path.ptr[k - 1] != '/') && (path.ptr[k - 1] != '\\')) {
        k--;
    }
    return str_sub(path, k, path.len - k);
}

static void gen_prerequisites(gen_t* g) {
    const out_desc_t* d = g->d;
    if (d->reflection) {
        l(g, "#include <string.h>\n");
    }
    l(g, "#if !defined(SOKOL_GFX_INCLUDED)\n");
    l(g, "#error \"Please include sokol_gfx.h before %.*s\"\n", STR_ARG(basename_of(d->output_path)));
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
            str_t pn = d->refl->programs.items[i].name;
            str_t m = g->mod;
            l(g, "const sg_shader_desc* %.*s%.*s_shader_desc(sg_backend backend);\n", STR_ARG(m), STR_ARG(pn));
            if (d->reflection) {
                l(g, "int %.*s%.*s_attr_slot(const char* attr_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "int %.*s%.*s_texture_slot(const char* tex_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "int %.*s%.*s_sampler_slot(const char* smp_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "int %.*s%.*s_uniformblock_slot(const char* ub_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "size_t %.*s%.*s_uniformblock_size(const char* ub_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "int %.*s%.*s_storagebuffer_slot(const char* sbuf_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "int %.*s%.*s_storageimage_slot(const char* simg_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "int %.*s%.*s_uniform_offset(const char* ub_name, const char* u_name);\n", STR_ARG(m), STR_ARG(pn));
                l(g, "sg_glsl_shader_uniform %.*s%.*s_uniform_desc(const char* ub_name, const char* u_name);\n", STR_ARG(m), STR_ARG(pn));
            }
        }
    }
}

static void gen_consts(gen_t* g) {
    const input_t* inp = g->d->inp;
    for (int i = 0; i < inp->consts.len; i++) {
        const input_const_t* c = &inp->consts.items[i];
        const char* suffix = (c->type == CONST_TYPE_UINT) ? "u" : "";
        if (c->type == CONST_TYPE_BOOL) {
            l(g, "#define %.*s%.*s (%s)\n", STR_ARG(g->mod), STR_ARG(c->name), c->value ? "true" : "false");
        } else {
            l(g, "#define %.*s%.*s (%lld%s)\n", STR_ARG(g->mod), STR_ARG(c->name), (long long)c->value, suffix);
        }
    }
}

static void gen_slot_consts(gen_t* g) {
    const refl_t* r = g->d->refl;
    for (int i = 0; i < r->programs.len; i++) {
        const refl_program_t* p = &r->programs.items[i];
        if (!p->stages[STAGE_VS]) {
            continue;
        }
        for (int k = 0; k < REFL_MAX_ATTRS; k++) {
            const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
            if (a->slot >= 0) {
                l(g, "#define ATTR_%.*s%.*s_%.*s (%d)\n", STR_ARG(g->mod), STR_ARG(p->name), STR_ARG(a->name), a->slot);
            }
        }
    }
    const refl_bindings_t* b = &r->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        l(g, "#define UB_%.*s%.*s (%d)\n", STR_ARG(g->mod), STR_ARG(b->ubs.items[i].name), b->ubs.items[i].slot);
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        l(g, "#define VIEW_%.*s%.*s (%d)\n", STR_ARG(g->mod), STR_ARG(b->sbufs.items[i].name), b->sbufs.items[i].slot);
    }
    for (int i = 0; i < b->simgs.len; i++) {
        l(g, "#define VIEW_%.*s%.*s (%d)\n", STR_ARG(g->mod), STR_ARG(b->simgs.items[i].name), b->simgs.items[i].slot);
    }
    for (int i = 0; i < b->textures.len; i++) {
        l(g, "#define VIEW_%.*s%.*s (%d)\n", STR_ARG(g->mod), STR_ARG(b->textures.items[i].name), b->textures.items[i].slot);
    }
    for (int i = 0; i < b->samplers.len; i++) {
        l(g, "#define SMP_%.*s%.*s (%d)\n", STR_ARG(g->mod), STR_ARG(b->samplers.items[i].name), b->samplers.items[i].slot);
    }
}

static void gen_ub_decl(gen_t* g, const refl_ub_t* ub) {
    l(g, "#pragma pack(push,1)\n");
    int cur = 0;
    str_t sn = struct_name(g, ub->name);
    l_open(g, "SOKOL_SHDC_ALIGN(%d) typedef struct %.*s {\n", ub->layout.align, STR_ARG(sn));
    for (int i = 0; i < ub->layout.num_items; i++) {
        const refl_type_t* u = &ub->layout.items[i];
        if (u->offset > cur) {
            l(g, "uint8_t _pad_%d[%d];\n", cur, u->offset - cur);
            cur = u->offset;
        }
        const input_ctype_t* ct = ctype(g, u);
        if (ct) {
            if (u->array_count == 0) {
                l(g, "%.*s %.*s;\n", STR_ARG(ct->c_type), STR_ARG(u->name));
            } else {
                l(g, "%.*s %.*s[%d];\n", STR_ARG(ct->c_type), STR_ARG(u->name), u->array_count);
            }
        } else {
            const char* ut = uniform_type(u);
            const char* base = ((u->base == REFL_BASE_INT) ? "int" : "float");
            int n = !ut ? 0 : (u->cols == 4) ? 16 : u->rows;
            if (u->array_count == 0) {
                if (!ut) {
                    l(g, "INVALID_UNIFORM_TYPE;\n");
                } else if (n == 1) {
                    l(g, "%s %.*s;\n", base, STR_ARG(u->name));
                } else {
                    l(g, "%s %.*s[%d];\n", base, STR_ARG(u->name), n);
                }
            } else if (ut && ((n == 4) || (n == 16))) {
                l(g, "%s %.*s[%d][%d];\n", base, STR_ARG(u->name), u->array_count, n);
            } else {
                l(g, "INVALID_UNIFORM_TYPE;\n");
            }
        }
        cur += u->size;
    }
    int r16 = roundup(cur, 16);
    if (cur < r16) {
        l(g, "uint8_t _pad_%d[%d];\n", cur, r16 - cur);
    }
    l_close(g, "} %.*s;\n", STR_ARG(sn));
    l(g, "#pragma pack(pop)\n");
}

static void gen_struct_interior(gen_t* g, const refl_type_t* st, int pad_to) {
    int cur = 0;
    for (int i = 0; i < st->num_items; i++) {
        const refl_type_t* it = &st->items[i];
        if (it->offset > cur) {
            l(g, "uint8_t _pad_%d[%d];\n", cur, it->offset - cur);
            cur = it->offset;
        }
        if (it->base == REFL_BASE_STRUCT) {
            l_open(g, "struct {\n");
            gen_struct_interior(g, it, it->size);
            if (it->array_count == 0) {
                l_close(g, "} %.*s;\n", STR_ARG(it->name));
            } else {
                l_close(g, "} %.*s[%d];\n", STR_ARG(it->name), it->array_count);
            }
        } else if (ctype(g, it)) {
            const input_ctype_t* ct = ctype(g, it);
            if (it->array_count == 0) {
                l(g, "%.*s %.*s;\n", STR_ARG(ct->c_type), STR_ARG(it->name));
            } else {
                l(g, "%.*s %.*s[%d];\n", STR_ARG(ct->c_type), STR_ARG(it->name), it->array_count);
            }
        } else {
            const char* base = 0;
            int n = it->cols * it->rows;
            switch (it->base) {
                case REFL_BASE_BOOL:
                case REFL_BASE_INT: base = "int32_t"; break;
                case REFL_BASE_UINT: base = "uint32_t"; break;
                case REFL_BASE_FLOAT: base = "float"; break;
                case REFL_BASE_INT64: base = "int64_t"; n = 1; break;
                case REFL_BASE_UINT64: base = "uint64_t"; n = 1; break;
                default: break;
            }
            if (!base) {
                l(g, "INVALID_TYPE\n");
            } else if (it->array_count == 0) {
                if (n == 1) {
                    l(g, "%s %.*s;\n", base, STR_ARG(it->name));
                } else {
                    l(g, "%s %.*s[%d];\n", base, STR_ARG(it->name), n);
                }
            } else if (n == 1) {
                l(g, "%s %.*s[%d];\n", base, STR_ARG(it->name), it->array_count);
            } else {
                l(g, "%s %.*s[%d][%d];\n", base, STR_ARG(it->name), it->array_count, n);
            }
        }
        cur += it->size;
    }
    if (cur < pad_to) {
        l(g, "uint8_t _pad_%d[%d];\n", cur, pad_to - cur);
    }
}

static void gen_sbuf_decl(gen_t* g, const refl_type_t* st) {
    l(g, "#pragma pack(push,1)\n");
    str_t sn = struct_name(g, st->struct_name);
    l_open(g, "SOKOL_SHDC_ALIGN(%d) typedef struct %.*s {\n", st->align, STR_ARG(sn));
    gen_struct_interior(g, st, st->size);
    l_close(g, "} %.*s;\n", STR_ARG(sn));
    l(g, "#pragma pack(pop)\n");
}

// --- shader arrays ---

static bool is_stage_snippet(const input_snippet_t* s) {
    return (s->kind == SNIPPET_VS) || (s->kind == SNIPPET_FS) || (s->kind == SNIPPET_CS);
}

static str_t source_of(gen_t* g, slang_t sl, int snippet) {
    return g->d->sources[(int)sl * g->d->num_snippets + snippet];
}

static void gen_shader_arrays(gen_t* g) {
    const out_desc_t* d = g->d;
    for (int sl = 0; sl < SLANG_NUM; sl++) {
        if (!(d->slangs & SLANG_BIT(sl))) {
            continue;
        }
        for (int sn = 0; sn < d->inp->snippets.len; sn++) {
            const input_snippet_t* s = &d->inp->snippets.items[sn];
            if (!is_stage_snippet(s)) {
                continue;
            }
            str_t src = source_of(g, (slang_t)sl, sn);
            // source as comment, "/*" and "*/" and tabs replaced
            l(g, "/*\n");
            int start = 0;
            for (int k = 0; k <= src.len; k++) {
                if ((k == src.len) || (src.ptr[k] == '\n')) {
                    if ((k == src.len) && (start == k)) {
                        break;
                    }
                    strbuf_t line;
                    sb_init(&line, g->a);
                    for (int j = start; j < k; j++) {
                        char ch = src.ptr[j];
                        char nx = (j + 1 < k) ? src.ptr[j + 1] : 0;
                        if ((ch == '/') && (nx == '*')) {
                            sb_puts(&line, "/_");
                            j++;
                        } else if ((ch == '*') && (nx == '/')) {
                            sb_puts(&line, "_/");
                            j++;
                        } else if (ch == '\t') {
                            sb_putc(&line, ' ');
                        } else if (ch != '\r') {
                            sb_putc(&line, ch);
                        }
                    }
                    cbl(g, "%.*s\n", STR_ARG(sb_str(&line)));
                    start = k + 1;
                }
            }
            l(g, "*/\n");
            if (d->ifdef) {
                l(g, "#if defined(%s)\n", slang_define((slang_t)sl));
            }
            int len = src.len + 1;
            l(g, "static const uint8_t %.*s%.*s_source_%s[%d] = {\n", STR_ARG(g->mod), STR_ARG(s->name), slang_name((slang_t)sl), len);
            for (int k = 0; k < len; k++) {
                if ((k & 15) == 0) {
                    l(g, "    ");
                }
                l(g, "0x%02x,", (k < src.len) ? (unsigned char)src.ptr[k] : 0);
                if ((k & 15) == 15) {
                    l(g, "\n");
                }
            }
            l(g, "\n};\n");
            if (d->ifdef) {
                l(g, "#endif\n");
            }
        }
    }
}

// --- shader desc functions ---

static const refl_stage_t* slang_stage(gen_t* g, slang_t sl, const refl_stage_t* st) {
    const refl_stage_t* s = g->d->stages[(int)sl * g->d->num_snippets + st->snippet];
    return s ? s : st;
}

static int find_tex_slot(const refl_bindings_t* b, str_t name) {
    for (int i = 0; i < b->textures.len; i++) {
        if (str_eq(b->textures.items[i].name, name)) {
            return b->textures.items[i].slot;
        }
    }
    return -1;
}

static int find_smp_slot(const refl_bindings_t* b, str_t name) {
    for (int i = 0; i < b->samplers.len; i++) {
        if (str_eq(b->samplers.items[i].name, name)) {
            return b->samplers.items[i].slot;
        }
    }
    return -1;
}

static void gen_desc_func(gen_t* g, const refl_program_t* p) {
    const out_desc_t* d = g->d;
    const refl_bindings_t* b = &p->bindings;
    l_open(g, "%sconst sg_shader_desc* %.*s%.*s_shader_desc(sg_backend backend) {\n", g->func_prefix, STR_ARG(g->mod), STR_ARG(p->name));
    for (int si = 0; si < SLANG_NUM; si++) {
        slang_t sl = (slang_t)si;
        if (!(d->slangs & SLANG_BIT(sl))) {
            continue;
        }
        if (d->ifdef) {
            l(g, "#if defined(%s)\n", slang_define(sl));
        }
        l_open(g, "if (backend == %s) {\n", backend_name(sl));
        l(g, "static sg_shader_desc desc;\n");
        l(g, "static bool valid;\n");
        l_open(g, "if (!valid) {\n");
        l(g, "valid = true;\n");
        static const char* funcs[STAGE_NUM] = { "desc.vertex_func", "desc.fragment_func", "desc.compute_func" };
        for (int s = 0; s < STAGE_NUM; s++) {
            const refl_stage_t* st = p->stages[s];
            if (!st) {
                continue;
            }
            l(g, "%s.source = (const char*)%.*s%.*s_source_%s;\n", funcs[s], STR_ARG(g->mod), STR_ARG(st->snippet_name), slang_name(sl));
            const char* tgt = hlsl_target(sl, (stage_t)s);
            if (tgt) {
                l(g, "%s.d3d11_target = \"%s\";\n", funcs[s], tgt);
            }
            l(g, "%s.entry = \"%s\";\n", funcs[s], entry_name(sl));
        }
        if (is_msl(sl) && p->stages[STAGE_CS]) {
            const refl_stage_t* cs = p->stages[STAGE_CS];
            l(g, "desc.mtl_threads_per_threadgroup.x = %d;\n", cs->wg_size[0]);
            l(g, "desc.mtl_threads_per_threadgroup.y = %d;\n", cs->wg_size[1]);
            l(g, "desc.mtl_threads_per_threadgroup.z = %d;\n", cs->wg_size[2]);
        }
        if (p->stages[STAGE_VS]) {
            for (int k = 0; k < REFL_MAX_ATTRS; k++) {
                const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
                if (a->slot < 0) {
                    continue;
                }
                l(g, "desc.attrs[%d].base_type = %s;\n", k, attr_base_type(a->type.base));
                if (is_glsl(sl)) {
                    l(g, "desc.attrs[%d].glsl_name = \"%.*s\";\n", k, STR_ARG(a->name));
                } else if (is_hlsl(sl)) {
                    l(g, "desc.attrs[%d].hlsl_sem_name = \"TEXCOORD\";\n", k);
                    l(g, "desc.attrs[%d].hlsl_sem_index = %d;\n", k, a->slot);
                }
            }
        }
        for (int slot = 0; slot < REFL_MAX_UBS; slot++) {
            for (int i = 0; i < b->ubs.len; i++) {
                const refl_ub_t* ub = &b->ubs.items[i];
                if (ub->slot != slot) {
                    continue;
                }
                str_t ubn = str_fmt(g->a, "desc.uniform_blocks[%d]", slot);
                l(g, "%.*s.stage = %s;\n", STR_ARG(ubn), stage_name(ub->stage));
                l(g, "%.*s.layout = SG_UNIFORMLAYOUT_STD140;\n", STR_ARG(ubn));
                l(g, "%.*s.size = %d;\n", STR_ARG(ubn), roundup(ub->layout.size, 16));
                if (is_hlsl(sl)) {
                    l(g, "%.*s.hlsl_register_b_n = %d;\n", STR_ARG(ubn), ub->hlsl_b);
                } else if (is_msl(sl)) {
                    l(g, "%.*s.msl_buffer_n = %d;\n", STR_ARG(ubn), ub->msl_buffer);
                } else if (is_wgsl(sl)) {
                    l(g, "%.*s.wgsl_group0_binding_n = %d;\n", STR_ARG(ubn), ub->wgsl_binding);
                } else if (is_spirv(sl)) {
                    l(g, "%.*s.spirv_set0_binding_n = %d;\n", STR_ARG(ubn), ub->spirv_binding);
                } else if (is_glsl(sl) && (ub->layout.num_items > 0)) {
                    if (ub->flattened) {
                        l(g, "%.*s.glsl_uniforms[0].type = %s;\n", STR_ARG(ubn), flattened_type(&ub->layout.items[0]));
                        l(g, "%.*s.glsl_uniforms[0].array_count = %d;\n", STR_ARG(ubn), roundup(ub->layout.size, 16) / 16);
                        l(g, "%.*s.glsl_uniforms[0].glsl_name = \"%.*s\";\n", STR_ARG(ubn), STR_ARG(ub->name));
                    } else {
                        // the instance name of the slang's own module
                        str_t inst = ub->inst_name;
                        const refl_stage_t* st = p->stages[ub->stage] ? slang_stage(g, sl, p->stages[ub->stage]) : 0;
                        for (int j = 0; st && (j < st->bindings.ubs.len); j++) {
                            if (str_eq(st->bindings.ubs.items[j].name, ub->name)) {
                                inst = st->bindings.ubs.items[j].inst_name;
                            }
                        }
                        for (int u = 0; u < ub->layout.num_items; u++) {
                            const refl_type_t* it = &ub->layout.items[u];
                            const char* ut = uniform_type(it);
                            l(g, "%.*s.glsl_uniforms[%d].type = %s;\n", STR_ARG(ubn), u, ut ? ut : "INVALID");
                            l(g, "%.*s.glsl_uniforms[%d].array_count = %d;\n", STR_ARG(ubn), u, it->array_count);
                            l(g, "%.*s.glsl_uniforms[%d].glsl_name = \"%.*s.%.*s\";\n", STR_ARG(ubn), u, STR_ARG(inst), STR_ARG(it->name));
                        }
                    }
                }
            }
        }
        for (int slot = 0; slot < REFL_MAX_VIEWS; slot++) {
            for (int i = 0; i < b->textures.len; i++) {
                const refl_texture_t* t = &b->textures.items[i];
                if (t->slot != slot) {
                    continue;
                }
                str_t tn = str_fmt(g->a, "desc.views[%d].texture", slot);
                l(g, "%.*s.stage = %s;\n", STR_ARG(tn), stage_name(t->stage));
                l(g, "%.*s.image_type = %s;\n", STR_ARG(tn), refl_image_type_name(t->type));
                l(g, "%.*s.sample_type = %s;\n", STR_ARG(tn), sample_type_c(t->sample_type));
                l(g, "%.*s.multisampled = %s;\n", STR_ARG(tn), bool_str(t->multisampled));
                if (is_hlsl(sl)) {
                    l(g, "%.*s.hlsl_register_t_n = %d;\n", STR_ARG(tn), t->hlsl_t);
                } else if (is_msl(sl)) {
                    l(g, "%.*s.msl_texture_n = %d;\n", STR_ARG(tn), t->msl_texture);
                } else if (is_wgsl(sl)) {
                    l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(tn), t->wgsl_binding);
                } else if (is_spirv(sl)) {
                    l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(tn), t->spirv_binding);
                }
            }
            for (int i = 0; i < b->sbufs.len; i++) {
                const refl_sbuf_t* sb = &b->sbufs.items[i];
                if (sb->slot != slot) {
                    continue;
                }
                str_t sbn = str_fmt(g->a, "desc.views[%d].storage_buffer", slot);
                l(g, "%.*s.stage = %s;\n", STR_ARG(sbn), stage_name(sb->stage));
                l(g, "%.*s.readonly = %s;\n", STR_ARG(sbn), bool_str(sb->readonly));
                if (is_hlsl(sl)) {
                    if (sb->hlsl_t >= 0) {
                        l(g, "%.*s.hlsl_register_t_n = %d;\n", STR_ARG(sbn), sb->hlsl_t);
                    }
                    if (sb->hlsl_u >= 0) {
                        l(g, "%.*s.hlsl_register_u_n = %d;\n", STR_ARG(sbn), sb->hlsl_u);
                    }
                } else if (is_msl(sl)) {
                    l(g, "%.*s.msl_buffer_n = %d;\n", STR_ARG(sbn), sb->msl_buffer);
                } else if (is_wgsl(sl)) {
                    l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(sbn), sb->wgsl_binding);
                } else if (is_spirv(sl)) {
                    l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(sbn), sb->spirv_binding);
                } else if (is_glsl(sl)) {
                    l(g, "%.*s.glsl_binding_n = %d;\n", STR_ARG(sbn), sb->glsl_binding);
                }
            }
            for (int i = 0; i < b->simgs.len; i++) {
                const refl_simg_t* si2 = &b->simgs.items[i];
                if (si2->slot != slot) {
                    continue;
                }
                str_t sin = str_fmt(g->a, "desc.views[%d].storage_image", slot);
                const char* pf = refl_pixel_format_name(si2->format);
                l(g, "%.*s.stage = %s;\n", STR_ARG(sin), stage_name(si2->stage));
                l(g, "%.*s.image_type = %s;\n", STR_ARG(sin), refl_image_type_name(si2->type));
                l(g, "%.*s.access_format = %s;\n", STR_ARG(sin), pf ? pf : "INVALID");
                l(g, "%.*s.writeonly = %s;\n", STR_ARG(sin), bool_str(si2->writeonly));
                if (is_hlsl(sl)) {
                    l(g, "%.*s.hlsl_register_u_n = %d;\n", STR_ARG(sin), si2->hlsl_u);
                } else if (is_msl(sl)) {
                    l(g, "%.*s.msl_texture_n = %d;\n", STR_ARG(sin), si2->msl_texture);
                } else if (is_wgsl(sl)) {
                    l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(sin), si2->wgsl_binding);
                } else if (is_spirv(sl)) {
                    l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(sin), si2->spirv_binding);
                } else if (is_glsl(sl)) {
                    l(g, "%.*s.glsl_binding_n = %d;\n", STR_ARG(sin), si2->glsl_binding);
                }
            }
        }
        for (int slot = 0; slot < REFL_MAX_SAMPLERS; slot++) {
            for (int i = 0; i < b->samplers.len; i++) {
                const refl_sampler_t* s = &b->samplers.items[i];
                if (s->slot != slot) {
                    continue;
                }
                str_t sn = str_fmt(g->a, "desc.samplers[%d]", slot);
                l(g, "%.*s.stage = %s;\n", STR_ARG(sn), stage_name(s->stage));
                l(g, "%.*s.sampler_type = %s;\n", STR_ARG(sn), sampler_type_c(s->type));
                if (is_hlsl(sl)) {
                    l(g, "%.*s.hlsl_register_s_n = %d;\n", STR_ARG(sn), s->hlsl_s);
                } else if (is_msl(sl)) {
                    l(g, "%.*s.msl_sampler_n = %d;\n", STR_ARG(sn), s->msl_sampler);
                } else if (is_wgsl(sl)) {
                    l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(sn), s->wgsl_binding);
                } else if (is_spirv(sl)) {
                    l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(sn), s->spirv_binding);
                }
            }
        }
        for (int slot = 0; slot < REFL_MAX_PAIRS; slot++) {
            for (int i = 0; i < b->pairs.len; i++) {
                const refl_pair_t* tp = &b->pairs.items[i];
                if (tp->slot != slot) {
                    continue;
                }
                str_t tsn = str_fmt(g->a, "desc.texture_sampler_pairs[%d]", slot);
                l(g, "%.*s.stage = %s;\n", STR_ARG(tsn), stage_name(tp->stage));
                l(g, "%.*s.view_slot = %d;\n", STR_ARG(tsn), find_tex_slot(b, tp->tex_name));
                l(g, "%.*s.sampler_slot = %d;\n", STR_ARG(tsn), find_smp_slot(b, tp->smp_name));
                if (is_glsl(sl)) {
                    l(g, "%.*s.glsl_name = \"%.*s\";\n", STR_ARG(tsn), STR_ARG(tp->name));
                }
            }
        }
        l(g, "desc.label = \"%.*s%.*s_shader\";\n", STR_ARG(g->mod), STR_ARG(p->name));
        l_close(g, "}\n");
        l(g, "return &desc;\n");
        l_close(g, "}\n");
        if (d->ifdef) {
            l(g, "#endif /* %s */\n", slang_define(sl));
        }
    }
    l(g, "return 0;\n");
    l_close(g, "}\n");
}

// --- reflection functions ---

static void refl_func_begin(gen_t* g, const char* ret, str_t prog, const char* fn, const char* params, const char* voids) {
    l_open(g, "%s%s %.*s%.*s_%s(%s) {\n", g->func_prefix, ret, STR_ARG(g->mod), STR_ARG(prog), fn, params);
    l(g, "%s\n", voids);
}

static void refl_case(gen_t* g, const char* var, str_t name, const char* ret_fmt, ...) {
    l_open(g, "if (0 == strcmp(%s, \"%.*s\")) {\n", var, STR_ARG(name));
    for (int i = 0; i < g->indent; i++) {
        sb_putc(&g->sb, ' ');
    }
    sb_puts(&g->sb, "return ");
    va_list args;
    va_start(args, ret_fmt);
    sb_vprintf(&g->sb, ret_fmt, args);
    va_end(args);
    sb_puts(&g->sb, ";\n");
    l_close(g, "}\n");
}

static void gen_refl_funcs(gen_t* g, const refl_program_t* p) {
    const refl_bindings_t* b = &p->bindings;
    refl_func_begin(g, "int", p->name, "attr_slot", "const char* attr_name", "(void)attr_name;");
    if (p->stages[STAGE_VS]) {
        for (int k = 0; k < REFL_MAX_ATTRS; k++) {
            const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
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
        str_t sn = struct_name(g, b->ubs.items[i].name);
        refl_case(g, "ub_name", b->ubs.items[i].name, "sizeof(%.*s)", STR_ARG(sn));
    }
    l(g, "return 0;\n");
    l_close(g, "}\n");
    refl_func_begin(g, "int", p->name, "uniform_offset", "const char* ub_name, const char* u_name", "(void)ub_name; (void)u_name;");
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (0 == strcmp(ub_name, \"%.*s\")) {\n", STR_ARG(ub->name));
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
        const refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (0 == strcmp(ub_name, \"%.*s\")) {\n", STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            const refl_type_t* it = &ub->layout.items[u];
            const char* ut = uniform_type(it);
            l_open(g, "if (0 == strcmp(u_name, \"%.*s\")) {\n", STR_ARG(it->name));
            l(g, "res.type = %s;\n", ut ? ut : "INVALID");
            l(g, "res.array_count = %d;\n", it->array_count);
            l(g, "res.glsl_name = \"%.*s\";\n", STR_ARG(it->name));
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

str_t out_sokol(arena_t* a, const out_desc_t* desc) {
    gen_t g;
    memset(&g, 0, sizeof(g));
    g.a = a;
    g.d = desc;
    sb_init(&g.sb, a);
    str_t mod = (desc->inp->module.len > 0) ? desc->inp->module : desc->module;
    g.mod = (mod.len > 0) ? str_fmt(a, "%.*s_", STR_ARG(mod)) : STR("");
    g.func_prefix = desc->impl ? "" : "static inline ";

    l(&g, "#pragma once\n");
    for (int i = 0; i < desc->inp->headers.len; i++) {
        l(&g, "%.*s\n", STR_ARG(desc->inp->headers.items[i]));
    }
    gen_header(&g);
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
    gen_shader_arrays(&g);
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
    return sb_str(&g.sb);
}

// --- bare output ---

static const char* bare_ext(slang_t s) {
    switch (slang_family(s)) {
        case FAMILY_GLSL: return ".glsl";
        case FAMILY_HLSL: return ".hlsl";
        case FAMILY_MSL: return ".metal";
        case FAMILY_WGSL: return ".wgsl";
        default: return "";
    }
}

bool out_bare(arena_t* a, diag_t* d, const out_desc_t* desc) {
    static const char* stages[STAGE_NUM] = { "vertex", "fragment", "compute" };
    str_t mod = (desc->inp->module.len > 0) ? desc->inp->module : desc->module;
    str_t prefix = (mod.len > 0) ? str_fmt(a, "%.*s_", STR_ARG(mod)) : STR("");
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
                str_t path = str_fmt(a, "%.*s_%.*s%.*s_%s_%s%s", STR_ARG(desc->output_path), STR_ARG(prefix), STR_ARG(p->name), slang_name((slang_t)sl),
                    stages[s], bare_ext((slang_t)sl));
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
