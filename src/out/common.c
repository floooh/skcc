// LLM maintained
// parts of the sokol writers that C (out/clang.c) and Zig (out/zig.c) share,
// as the sokol-shdc generator base class: line writer, names, comment header,
// shader arrays and the fields of the shader desc.
#include "out/common.h"
#include <ctype.h>
#include <stdarg.h>
#include <string.h>

void out_gen_init(out_gen_t* g, arena_t* a, const out_desc_t* desc, out_lang_t lang) {
    memset(g, 0, sizeof(*g));
    g->a = a;
    g->d = desc;
    g->lang = lang;
    sb_init(&g->sb, a);
    // Zig code has no module prefix (Zig files are namespaces)
    g->prefix = (lang == OUT_LANG_C) ? out_prefix(a, desc) : STR("");
}

static void indent(out_gen_t* g, int n) {
    for (int i = 0; i < n; i++) {
        sb_putc(&g->sb, ' ');
    }
}

void out_l(out_gen_t* g, const char* fmt, ...) {
    indent(g, g->indent);
    va_list args;
    va_start(args, fmt);
    sb_vprintf(&g->sb, fmt, args);
    va_end(args);
}

void out_cbl(out_gen_t* g, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    str_t s = str_vfmt(g->a, fmt, args);
    va_end(args);
    // as sokol-shdc: prefix, indentation and text, trailing white space removed
    int n = s.len;
    while ((n > 0) && ((s.ptr[n - 1] == '\n') || (s.ptr[n - 1] == ' '))) {
        n--;
    }
    sb_puts(&g->sb, (g->lang == OUT_LANG_ZIG) ? "//" : "");
    if (n > 0) {
        indent(g, g->indent + 4);
        sb_put(&g->sb, str_sub(s, 0, n));
    }
    sb_putc(&g->sb, '\n');
}

static void cbl_start(out_gen_t* g) {
    out_l(g, (g->lang == OUT_LANG_ZIG) ? "//\n" : "/*\n");
}

static void cbl_end(out_gen_t* g) {
    out_l(g, (g->lang == OUT_LANG_ZIG) ? "//\n" : "*/\n");
}

// --- names ---

int out_roundup(int v, int r) {
    return (v + (r - 1)) & ~(r - 1);
}

const char* out_enum(const out_gen_t* g, const char* c_name) {
    // Zig: "SG_IMAGETYPE_2D" -> "._2D", "SG_SHADERSTAGE_VERTEX" -> ".VERTEX"
    if ((g->lang == OUT_LANG_C) || (strncmp(c_name, "SG_", 3) != 0)) {
        return c_name;
    }
    const char* p = strchr(c_name + 3, '_');
    if (!p) {
        return c_name;
    }
    p++;
    return str_cstr(g->a, str_fmt(g->a, "%s%s", isdigit((unsigned char)p[0]) ? "._" : ".", p));
}

// as sokol-shdc (pystring capitalize): parts split at '_', first letter upper, the rest lower
str_t out_pascal_case(arena_t* a, str_t name) {
    strbuf_t sb;
    sb_init(&sb, a);
    bool first = true;
    for (int i = 0; i < name.len; i++) {
        char c = name.ptr[i];
        if (c == '_') {
            first = true;
            continue;
        }
        sb_putc(&sb, (char)(first ? toupper((unsigned char)c) : tolower((unsigned char)c)));
        first = false;
    }
    return sb_str(&sb);
}

str_t out_camel_case(arena_t* a, str_t name) {
    str_t s = out_pascal_case(a, name);
    if (s.len > 0) {
        ((char*)s.ptr)[0] = (char)tolower((unsigned char)s.ptr[0]);
    }
    return s;
}

str_t out_struct_name(const out_gen_t* g, str_t name) {
    if (g->lang == OUT_LANG_ZIG) {
        return out_pascal_case(g->a, name);
    }
    return str_fmt(g->a, "%.*s%.*s_t", STR_ARG(g->prefix), STR_ARG(name));
}

const char* out_stage_name(stage_t s) {
    static const char* names[STAGE_NUM] = { "SG_SHADERSTAGE_VERTEX", "SG_SHADERSTAGE_FRAGMENT", "SG_SHADERSTAGE_COMPUTE" };
    return names[s];
}

const char* out_slang_define(slang_t s) {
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

const char* out_backend_name(slang_t s) {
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

static const char* sg_sample_type(sample_type_t t) {
    switch (t) {
        case SAMPLE_TYPE_FLOAT: return "SG_IMAGESAMPLETYPE_FLOAT";
        case SAMPLE_TYPE_DEPTH: return "SG_IMAGESAMPLETYPE_DEPTH";
        case SAMPLE_TYPE_SINT: return "SG_IMAGESAMPLETYPE_SINT";
        case SAMPLE_TYPE_UINT: return "SG_IMAGESAMPLETYPE_UINT";
        case SAMPLE_TYPE_UNFILTERABLE_FLOAT: return "SG_IMAGESAMPLETYPE_UNFILTERABLE_FLOAT";
        default: return "INVALID";
    }
}

static const char* sg_sampler_type(sampler_type_t t) {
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

const char* out_uniform_type(const refl_type_t* t) {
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

static const char* pixel_format(uint32_t format) {
    const char* pf = refl_pixel_format_name(format);
    return pf ? pf : "INVALID";
}

static const char* bool_str(bool b) {
    return b ? "true" : "false";
}

const input_ctype_t* out_ctype(const out_gen_t* g, const refl_type_t* t) {
    const char* gt = refl_type_glsl(t);
    for (int i = 0; i < g->d->inp->ctypes.len; i++) {
        if (str_eq_cstr(g->d->inp->ctypes.items[i].glsl_type, gt)) {
            return &g->d->inp->ctypes.items[i];
        }
    }
    return 0;
}

// --- comment header ---

void out_gen_header(out_gen_t* g) {
    const out_desc_t* d = g->d;
    const refl_t* r = d->refl;
    const bool zig = (g->lang == OUT_LANG_ZIG);
    cbl_start(g);
    out_cbl(g, "#version:%d# (machine generated, don't edit!)\n", d->genver);
    out_cbl(g, "\n");
    out_cbl(g, "Generated by skcc (sokol-shdc compatible)\n");
    out_cbl(g, "\n");
    if (!d->no_log_cmdline) {
        out_cbl(g, "Cmdline:\n");
        g->indent += 4;
        out_cbl(g, "%.*s\n", STR_ARG(d->cmdline));
        g->indent -= 4;
        out_cbl(g, "\n");
    }
    out_cbl(g, "Overview:\n");
    out_cbl(g, "=========\n");
    for (int i = 0; i < r->programs.len; i++) {
        const refl_program_t* p = &r->programs.items[i];
        out_cbl(g, "Shader program: '%.*s':\n", STR_ARG(p->name));
        g->indent += 4;
        if (zig) {
            out_cbl(g, "Get shader desc: shd.%.*sShaderDesc(sg.queryBackend());\n", STR_ARG(out_camel_case(g->a, p->name)));
        } else {
            out_cbl(g, "Get shader desc: %.*s%.*s_shader_desc(sg_query_backend());\n", STR_ARG(g->prefix), STR_ARG(p->name));
        }
        static const char* kinds[STAGE_NUM] = { "Vertex", "Fragment", "Compute" };
        for (int s = 0; s < STAGE_NUM; s++) {
            if (p->stages[s]) {
                out_cbl(g, "%s Shader: %.*s\n", kinds[s], STR_ARG(p->stages[s]->snippet_name));
            }
        }
        if (p->stages[STAGE_VS]) {
            out_cbl(g, "Attributes:\n");
            g->indent += 4;
            for (int k = 0; k < REFL_MAX_ATTRS; k++) {
                const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
                if (a->slot >= 0) {
                    out_cbl(g, "ATTR_%.*s%.*s_%.*s => %d\n", STR_ARG(g->prefix), STR_ARG(p->name), STR_ARG(a->name), a->slot);
                }
            }
            g->indent -= 4;
        }
        g->indent -= 4;
    }
    const char* lang = zig ? "Zig" : "C";
    out_cbl(g, "Bindings:\n");
    g->indent += 4;
    const refl_bindings_t* b = &r->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* ub = &b->ubs.items[i];
        out_cbl(g, "Uniform block '%.*s':\n", STR_ARG(ub->name));
        g->indent += 4;
        out_cbl(g, "%s struct: %.*s\n", lang, STR_ARG(out_struct_name(g, ub->name)));
        out_cbl(g, "Bind slot: UB_%.*s%.*s => %d\n", STR_ARG(g->prefix), STR_ARG(ub->name), ub->slot);
        g->indent -= 4;
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        const refl_sbuf_t* sb = &b->sbufs.items[i];
        out_cbl(g, "Storage buffer '%.*s':\n", STR_ARG(sb->name));
        g->indent += 4;
        str_t item = (sb->layout.num_items > 0) ? sb->layout.items[0].struct_name : STR("");
        out_cbl(g, "%s struct: %.*s\n", lang, STR_ARG(out_struct_name(g, item)));
        out_cbl(g, "Bind slot: VIEW_%.*s%.*s => %d\n", STR_ARG(g->prefix), STR_ARG(sb->name), sb->slot);
        out_cbl(g, "Readonly: %s\n", bool_str(sb->readonly));
        g->indent -= 4;
    }
    for (int i = 0; i < b->simgs.len; i++) {
        const refl_simg_t* si = &b->simgs.items[i];
        out_cbl(g, "Storage image '%.*s':\n", STR_ARG(si->name));
        g->indent += 4;
        out_cbl(g, "Bind slot: VIEW_%.*s%.*s => %d\n", STR_ARG(g->prefix), STR_ARG(si->name), si->slot);
        out_cbl(g, "Image type: %s\n", out_enum(g, refl_image_type_name(si->type)));
        out_cbl(g, "Access format: %s\n", out_enum(g, pixel_format(si->format)));
        out_cbl(g, "Writeonly: %s\n", bool_str(si->writeonly));
        g->indent -= 4;
    }
    for (int i = 0; i < b->textures.len; i++) {
        const refl_texture_t* t = &b->textures.items[i];
        out_cbl(g, "Texture '%.*s':\n", STR_ARG(t->name));
        g->indent += 4;
        out_cbl(g, "Image type: %s\n", out_enum(g, refl_image_type_name(t->type)));
        out_cbl(g, "Sample type: %s\n", out_enum(g, sg_sample_type(t->sample_type)));
        out_cbl(g, "Multisampled: %s\n", bool_str(t->multisampled));
        out_cbl(g, "Bind slot: VIEW_%.*s%.*s => %d\n", STR_ARG(g->prefix), STR_ARG(t->name), t->slot);
        g->indent -= 4;
    }
    for (int i = 0; i < b->samplers.len; i++) {
        const refl_sampler_t* s = &b->samplers.items[i];
        out_cbl(g, "Sampler '%.*s':\n", STR_ARG(s->name));
        g->indent += 4;
        out_cbl(g, "Type: %s\n", out_enum(g, sg_sampler_type(s->type)));
        out_cbl(g, "Bind slot: SMP_%.*s%.*s => %d\n", STR_ARG(g->prefix), STR_ARG(s->name), s->slot);
        g->indent -= 4;
    }
    g->indent -= 4;
    cbl_end(g);
}

// --- shader arrays ---

// a source line for a comment: "/*" and "*/" broken up, tabs as spaces, no '\r'
static str_t comment_safe(arena_t* a, str_t line) {
    strbuf_t sb;
    sb_init(&sb, a);
    for (int i = 0; i < line.len; i++) {
        char ch = line.ptr[i];
        char nx = (i + 1 < line.len) ? line.ptr[i + 1] : 0;
        if ((ch == '/') && (nx == '*')) {
            sb_puts(&sb, "/_");
            i++;
        } else if ((ch == '*') && (nx == '/')) {
            sb_puts(&sb, "_/");
            i++;
        } else if (ch == '\t') {
            sb_putc(&sb, ' ');
        } else if (ch != '\r') {
            sb_putc(&sb, ch);
        }
    }
    return sb_str(&sb);
}

void out_gen_shader_arrays(out_gen_t* g) {
    out_shaders_t shaders = out_shaders(g->a, g->d);
    for (int i = 0; i < shaders.len; i++) {
        const out_shader_t* s = &shaders.items[i];
        cbl_start(g);
        str_t rest = s->text, line;
        while (out_next_line(&rest, &line)) {
            out_cbl(g, "%.*s\n", STR_ARG(comment_safe(g->a, line)));
        }
        cbl_end(g);
        if (g->lang == OUT_LANG_ZIG) {
            out_l(g, "const %.*s_%s_%s = [%d]u8 {\n", STR_ARG(s->snippet), s->kind, slang_name(s->slang), s->data.len);
        } else {
            if (g->d->ifdef) {
                out_l(g, "#if defined(%s)\n", out_slang_define(s->slang));
            }
            out_l(g, "static const uint8_t %.*s%.*s_%s_%s[%d] = {\n", STR_ARG(g->prefix), STR_ARG(s->snippet), s->kind, slang_name(s->slang), s->data.len);
        }
        out_bytes(&g->sb, s->data);
        out_l(g, "\n};\n");
        if ((g->lang == OUT_LANG_C) && g->d->ifdef) {
            out_l(g, "#endif\n");
        }
    }
}

// --- shader desc fields ---

static void stage_funcs(out_gen_t* g, const refl_program_t* p, slang_t sl) {
    const bool zig = (g->lang == OUT_LANG_ZIG);
    static const char* funcs[STAGE_NUM] = { "desc.vertex_func", "desc.fragment_func", "desc.compute_func" };
    for (int s = 0; s < STAGE_NUM; s++) {
        const refl_stage_t* st = p->stages[s];
        if (!st) {
            continue;
        }
        str_t bin = out_binary(g->d, sl, st->snippet);
        if (bin.len > 0) {
            // sokol-shdc: no d3d11_target for bytecode
            out_l(g, "%s.bytecode.ptr = %s%.*s%.*s_bytecode_%s;\n", funcs[s], zig ? "&" : "", STR_ARG(g->prefix), STR_ARG(st->snippet_name), slang_name(sl));
            out_l(g, "%s.bytecode.size = %d;\n", funcs[s], bin.len);
        } else {
            out_l(g, "%s.source = %s%.*s%.*s_source_%s;\n", funcs[s], zig ? "&" : "(const char*)", STR_ARG(g->prefix), STR_ARG(st->snippet_name), slang_name(sl));
            const char* tgt = out_hlsl_target(sl, (stage_t)s);
            if (tgt) {
                out_l(g, "%s.d3d11_target = \"%s\";\n", funcs[s], tgt);
            }
        }
        out_l(g, "%s.entry = \"%s\";\n", funcs[s], out_entry_name(sl));
    }
}

static void uniform_blocks(out_gen_t* g, const refl_program_t* p, slang_t sl) {
    const family_t f = slang_family(sl);
    const refl_bindings_t* b = &p->bindings;
    for (int slot = 0; slot < REFL_MAX_UBS; slot++) {
        for (int i = 0; i < b->ubs.len; i++) {
            const refl_ub_t* ub = &b->ubs.items[i];
            if (ub->slot != slot) {
                continue;
            }
            str_t ubn = str_fmt(g->a, "desc.uniform_blocks[%d]", slot);
            out_l(g, "%.*s.stage = %s;\n", STR_ARG(ubn), out_enum(g, out_stage_name(ub->stage)));
            out_l(g, "%.*s.layout = %s;\n", STR_ARG(ubn), out_enum(g, "SG_UNIFORMLAYOUT_STD140"));
            out_l(g, "%.*s.size = %d;\n", STR_ARG(ubn), out_roundup(ub->layout.size, 16));
            if (f == FAMILY_HLSL) {
                out_l(g, "%.*s.hlsl_register_b_n = %d;\n", STR_ARG(ubn), ub->hlsl_b);
            } else if (f == FAMILY_MSL) {
                out_l(g, "%.*s.msl_buffer_n = %d;\n", STR_ARG(ubn), ub->msl_buffer);
            } else if (f == FAMILY_WGSL) {
                out_l(g, "%.*s.wgsl_group0_binding_n = %d;\n", STR_ARG(ubn), ub->wgsl_binding);
            } else if (f == FAMILY_SPIRV) {
                out_l(g, "%.*s.spirv_set0_binding_n = %d;\n", STR_ARG(ubn), ub->spirv_binding);
            } else if ((f == FAMILY_GLSL) && (ub->layout.num_items > 0)) {
                if (ub->flattened) {
                    out_l(g, "%.*s.glsl_uniforms[0].type = %s;\n", STR_ARG(ubn), out_enum(g, flattened_type(&ub->layout.items[0])));
                    out_l(g, "%.*s.glsl_uniforms[0].array_count = %d;\n", STR_ARG(ubn), out_roundup(ub->layout.size, 16) / 16);
                    out_l(g, "%.*s.glsl_uniforms[0].glsl_name = \"%.*s\";\n", STR_ARG(ubn), STR_ARG(ub->name));
                } else {
                    str_t inst = out_ub_inst_name(g->d, p, ub, sl);
                    for (int u = 0; u < ub->layout.num_items; u++) {
                        const refl_type_t* it = &ub->layout.items[u];
                        const char* ut = out_uniform_type(it);
                        out_l(g, "%.*s.glsl_uniforms[%d].type = %s;\n", STR_ARG(ubn), u, ut ? out_enum(g, ut) : "INVALID");
                        out_l(g, "%.*s.glsl_uniforms[%d].array_count = %d;\n", STR_ARG(ubn), u, it->array_count);
                        out_l(g, "%.*s.glsl_uniforms[%d].glsl_name = \"%.*s.%.*s\";\n", STR_ARG(ubn), u, STR_ARG(inst), STR_ARG(it->name));
                    }
                }
            }
        }
    }
}

static void views(out_gen_t* g, const refl_bindings_t* b, slang_t sl) {
    const family_t f = slang_family(sl);
    for (int slot = 0; slot < REFL_MAX_VIEWS; slot++) {
        for (int i = 0; i < b->textures.len; i++) {
            const refl_texture_t* t = &b->textures.items[i];
            if (t->slot != slot) {
                continue;
            }
            str_t tn = str_fmt(g->a, "desc.views[%d].texture", slot);
            out_l(g, "%.*s.stage = %s;\n", STR_ARG(tn), out_enum(g, out_stage_name(t->stage)));
            out_l(g, "%.*s.image_type = %s;\n", STR_ARG(tn), out_enum(g, refl_image_type_name(t->type)));
            out_l(g, "%.*s.sample_type = %s;\n", STR_ARG(tn), out_enum(g, sg_sample_type(t->sample_type)));
            out_l(g, "%.*s.multisampled = %s;\n", STR_ARG(tn), bool_str(t->multisampled));
            if (f == FAMILY_HLSL) {
                out_l(g, "%.*s.hlsl_register_t_n = %d;\n", STR_ARG(tn), t->hlsl_t);
            } else if (f == FAMILY_MSL) {
                out_l(g, "%.*s.msl_texture_n = %d;\n", STR_ARG(tn), t->msl_texture);
            } else if (f == FAMILY_WGSL) {
                out_l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(tn), t->wgsl_binding);
            } else if (f == FAMILY_SPIRV) {
                out_l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(tn), t->spirv_binding);
            }
        }
        for (int i = 0; i < b->sbufs.len; i++) {
            const refl_sbuf_t* sb = &b->sbufs.items[i];
            if (sb->slot != slot) {
                continue;
            }
            str_t sbn = str_fmt(g->a, "desc.views[%d].storage_buffer", slot);
            out_l(g, "%.*s.stage = %s;\n", STR_ARG(sbn), out_enum(g, out_stage_name(sb->stage)));
            out_l(g, "%.*s.readonly = %s;\n", STR_ARG(sbn), bool_str(sb->readonly));
            if (f == FAMILY_HLSL) {
                if (sb->hlsl_t >= 0) {
                    out_l(g, "%.*s.hlsl_register_t_n = %d;\n", STR_ARG(sbn), sb->hlsl_t);
                }
                if (sb->hlsl_u >= 0) {
                    out_l(g, "%.*s.hlsl_register_u_n = %d;\n", STR_ARG(sbn), sb->hlsl_u);
                }
            } else if (f == FAMILY_MSL) {
                out_l(g, "%.*s.msl_buffer_n = %d;\n", STR_ARG(sbn), sb->msl_buffer);
            } else if (f == FAMILY_WGSL) {
                out_l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(sbn), sb->wgsl_binding);
            } else if (f == FAMILY_SPIRV) {
                out_l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(sbn), sb->spirv_binding);
            } else if (f == FAMILY_GLSL) {
                out_l(g, "%.*s.glsl_binding_n = %d;\n", STR_ARG(sbn), sb->glsl_binding);
            }
        }
        for (int i = 0; i < b->simgs.len; i++) {
            const refl_simg_t* si = &b->simgs.items[i];
            if (si->slot != slot) {
                continue;
            }
            str_t sin = str_fmt(g->a, "desc.views[%d].storage_image", slot);
            out_l(g, "%.*s.stage = %s;\n", STR_ARG(sin), out_enum(g, out_stage_name(si->stage)));
            out_l(g, "%.*s.image_type = %s;\n", STR_ARG(sin), out_enum(g, refl_image_type_name(si->type)));
            out_l(g, "%.*s.access_format = %s;\n", STR_ARG(sin), out_enum(g, pixel_format(si->format)));
            out_l(g, "%.*s.writeonly = %s;\n", STR_ARG(sin), bool_str(si->writeonly));
            if (f == FAMILY_HLSL) {
                out_l(g, "%.*s.hlsl_register_u_n = %d;\n", STR_ARG(sin), si->hlsl_u);
            } else if (f == FAMILY_MSL) {
                out_l(g, "%.*s.msl_texture_n = %d;\n", STR_ARG(sin), si->msl_texture);
            } else if (f == FAMILY_WGSL) {
                out_l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(sin), si->wgsl_binding);
            } else if (f == FAMILY_SPIRV) {
                out_l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(sin), si->spirv_binding);
            } else if (f == FAMILY_GLSL) {
                out_l(g, "%.*s.glsl_binding_n = %d;\n", STR_ARG(sin), si->glsl_binding);
            }
        }
    }
}

static void samplers(out_gen_t* g, const refl_bindings_t* b, slang_t sl) {
    const family_t f = slang_family(sl);
    for (int slot = 0; slot < REFL_MAX_SAMPLERS; slot++) {
        for (int i = 0; i < b->samplers.len; i++) {
            const refl_sampler_t* s = &b->samplers.items[i];
            if (s->slot != slot) {
                continue;
            }
            str_t sn = str_fmt(g->a, "desc.samplers[%d]", slot);
            out_l(g, "%.*s.stage = %s;\n", STR_ARG(sn), out_enum(g, out_stage_name(s->stage)));
            out_l(g, "%.*s.sampler_type = %s;\n", STR_ARG(sn), out_enum(g, sg_sampler_type(s->type)));
            if (f == FAMILY_HLSL) {
                out_l(g, "%.*s.hlsl_register_s_n = %d;\n", STR_ARG(sn), s->hlsl_s);
            } else if (f == FAMILY_MSL) {
                out_l(g, "%.*s.msl_sampler_n = %d;\n", STR_ARG(sn), s->msl_sampler);
            } else if (f == FAMILY_WGSL) {
                out_l(g, "%.*s.wgsl_group1_binding_n = %d;\n", STR_ARG(sn), s->wgsl_binding);
            } else if (f == FAMILY_SPIRV) {
                out_l(g, "%.*s.spirv_set1_binding_n = %d;\n", STR_ARG(sn), s->spirv_binding);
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
            out_l(g, "%.*s.stage = %s;\n", STR_ARG(tsn), out_enum(g, out_stage_name(tp->stage)));
            out_l(g, "%.*s.view_slot = %d;\n", STR_ARG(tsn), out_view_slot(b, tp->tex_name));
            out_l(g, "%.*s.sampler_slot = %d;\n", STR_ARG(tsn), out_sampler_slot(b, tp->smp_name));
            if (f == FAMILY_GLSL) {
                out_l(g, "%.*s.glsl_name = \"%.*s\";\n", STR_ARG(tsn), STR_ARG(tp->name));
            }
        }
    }
}

void out_gen_desc_fields(out_gen_t* g, const refl_program_t* p, slang_t sl) {
    stage_funcs(g, p, sl);
    if ((slang_family(sl) == FAMILY_MSL) && p->stages[STAGE_CS]) {
        const refl_stage_t* cs = p->stages[STAGE_CS];
        out_l(g, "desc.mtl_threads_per_threadgroup.x = %d;\n", cs->wg_size[0]);
        out_l(g, "desc.mtl_threads_per_threadgroup.y = %d;\n", cs->wg_size[1]);
        out_l(g, "desc.mtl_threads_per_threadgroup.z = %d;\n", cs->wg_size[2]);
    }
    if (p->stages[STAGE_VS]) {
        for (int k = 0; k < REFL_MAX_ATTRS; k++) {
            const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
            if (a->slot < 0) {
                continue;
            }
            out_l(g, "desc.attrs[%d].base_type = %s;\n", k, out_enum(g, attr_base_type(a->type.base)));
            if (slang_family(sl) == FAMILY_GLSL) {
                out_l(g, "desc.attrs[%d].glsl_name = \"%.*s\";\n", k, STR_ARG(a->name));
            } else if (slang_family(sl) == FAMILY_HLSL) {
                out_l(g, "desc.attrs[%d].hlsl_sem_name = \"TEXCOORD\";\n", k);
                out_l(g, "desc.attrs[%d].hlsl_sem_index = %d;\n", k, a->slot);
            }
        }
    }
    uniform_blocks(g, p, sl);
    views(g, &p->bindings, sl);
    samplers(g, &p->bindings, sl);
}
