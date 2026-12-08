// LLM maintained
// sokol Zig module writer (-f sokol_zig), as sokol-shdc generators/sokolzig.cc.
// The comment header, shader arrays and desc fields come from out/common.c.
#include "out/zig.h"
#include "out/common.h"

typedef out_gen_t gen_t;

#define l out_l
#define l_open OUT_OPEN
#define l_close OUT_CLOSE

static void gen_consts(gen_t* g) {
    const input_t* inp = g->d->inp;
    for (int i = 0; i < inp->consts.len; i++) {
        const input_const_t* c = &inp->consts.items[i];
        if (c->type == CONST_TYPE_BOOL) {
            l(g, "pub const %.*s: bool = %s;\n", STR_ARG(c->name), c->value ? "true" : "false");
        } else {
            const char* t = (c->type == CONST_TYPE_UINT) ? "u32" : "i32";
            l(g, "pub const %.*s: %s = %lld;\n", STR_ARG(c->name), t, (long long)c->value);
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
                l(g, "pub const ATTR_%.*s_%.*s = %d;\n", STR_ARG(p->name), STR_ARG(a->name), a->slot);
            }
        }
    }
    const refl_bindings_t* b = &r->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        l(g, "pub const UB_%.*s = %d;\n", STR_ARG(b->ubs.items[i].name), b->ubs.items[i].slot);
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        l(g, "pub const VIEW_%.*s = %d;\n", STR_ARG(b->sbufs.items[i].name), b->sbufs.items[i].slot);
    }
    for (int i = 0; i < b->simgs.len; i++) {
        l(g, "pub const VIEW_%.*s = %d;\n", STR_ARG(b->simgs.items[i].name), b->simgs.items[i].slot);
    }
    for (int i = 0; i < b->textures.len; i++) {
        l(g, "pub const VIEW_%.*s = %d;\n", STR_ARG(b->textures.items[i].name), b->textures.items[i].slot);
    }
    for (int i = 0; i < b->samplers.len; i++) {
        l(g, "pub const SMP_%.*s = %d;\n", STR_ARG(b->samplers.items[i].name), b->samplers.items[i].slot);
    }
}

// " align(N)," after the first item at offset 0, else " align(1),"
static void align_suffix(gen_t* g, int cur, int align) {
    sb_printf(&g->sb, " align(%d),\n", (cur == 0) ? align : 1);
}

static void pad(gen_t* g, int cur, int n) {
    l(g, "_pad_%d: [%d]u8 align(1) = undefined,\n", cur, n);
}

static void gen_ub_decl(gen_t* g, const refl_ub_t* ub) {
    l_open(g, "pub const %.*s = extern struct {\n", STR_ARG(out_struct_name(g, ub->name)));
    int cur = 0;
    for (int i = 0; i < ub->layout.num_items; i++) {
        const refl_type_t* u = &ub->layout.items[i];
        if (u->offset > cur) {
            pad(g, cur, u->offset - cur);
            cur = u->offset;
        }
        const input_ctype_t* ct = out_ctype(g, u);
        if (ct) {
            if (u->array_count == 0) {
                l(g, "%.*s: %.*s", STR_ARG(u->name), STR_ARG(ct->c_type));
            } else {
                l(g, "%.*s: [%d]%.*s", STR_ARG(u->name), u->array_count, STR_ARG(ct->c_type));
            }
        } else {
            const char* ut = out_uniform_type(u);
            const char* base = (u->base == REFL_BASE_INT) ? "i32" : "f32";
            int n = !ut ? 0 : (u->cols == 4) ? 16 : u->rows;
            if (u->array_count == 0) {
                if (!ut) {
                    l(g, "INVALID_UNIFORM_TYPE");
                } else if (n == 1) {
                    l(g, "%.*s: %s", STR_ARG(u->name), base);
                } else {
                    l(g, "%.*s: [%d]%s", STR_ARG(u->name), n, base);
                }
            } else if (ut && ((n == 4) || (n == 16))) {
                l(g, "%.*s: [%d][%d]%s", STR_ARG(u->name), u->array_count, n, base);
            } else {
                l(g, "INVALID_UNIFORM_TYPE;\n");
            }
        }
        align_suffix(g, cur, ub->layout.align);
        cur += u->size;
    }
    int r16 = out_roundup(cur, 16);
    if (cur < r16) {
        pad(g, cur, r16 - cur);
    }
    l_close(g, "};\n");
}

static void gen_struct_interior(gen_t* g, const refl_type_t* st, int align, int pad_to) {
    int cur = 0;
    for (int i = 0; i < st->num_items; i++) {
        const refl_type_t* it = &st->items[i];
        if (it->offset > cur) {
            pad(g, cur, it->offset - cur);
            cur = it->offset;
        }
        const input_ctype_t* ct = out_ctype(g, it);
        if (it->base == REFL_BASE_STRUCT) {
            if (it->array_count == 0) {
                l_open(g, "%.*s: extern struct {\n", STR_ARG(it->name));
            } else {
                l_open(g, "%.*s: [%d]extern struct {\n", STR_ARG(it->name), it->array_count);
            }
            gen_struct_interior(g, it, 1, it->size);
            l_close(g, "}");
        } else if (ct) {
            if (it->array_count == 0) {
                l(g, "%.*s: %.*s", STR_ARG(it->name), STR_ARG(ct->c_type));
            } else {
                l(g, "%.*s: [%d]%.*s", STR_ARG(it->name), it->array_count, STR_ARG(ct->c_type));
            }
        } else {
            const char* base = 0;
            int n = it->cols * it->rows;
            switch (it->base) {
                case REFL_BASE_BOOL:
                case REFL_BASE_INT: base = "i32"; break;
                case REFL_BASE_UINT: base = "u32"; break;
                case REFL_BASE_FLOAT: base = "f32"; break;
                case REFL_BASE_INT64: base = "i64"; n = 1; break;
                case REFL_BASE_UINT64: base = "u64"; n = 1; break;
                default: break;
            }
            str_t arr = (it->array_count > 0) ? str_fmt(g->a, "[%d]", it->array_count) : STR("");
            if (!base) {
                l(g, "INVALID_TYPE\n");
            } else if (n == 1) {
                l(g, "%.*s: %.*s%s", STR_ARG(it->name), STR_ARG(arr), base);
            } else {
                l(g, "%.*s: %.*s[%d]%s", STR_ARG(it->name), STR_ARG(arr), n, base);
            }
        }
        align_suffix(g, cur, align);
        cur += it->size;
    }
    if (cur < pad_to) {
        pad(g, cur, pad_to - cur);
    }
}

static void gen_sbuf_decl(gen_t* g, const refl_type_t* st) {
    l_open(g, "pub const %.*s = extern struct {\n", STR_ARG(out_struct_name(g, st->struct_name)));
    gen_struct_interior(g, st, st->align, st->size);
    l_close(g, "};\n");
}

static void gen_desc_func(gen_t* g, const refl_program_t* p) {
    const out_desc_t* d = g->d;
    l_open(g, "pub fn %.*sShaderDesc(backend: sg.Backend) sg.ShaderDesc {\n", STR_ARG(out_camel_case(g->a, p->name)));
    l(g, "var desc: sg.ShaderDesc = .{};\n");
    l(g, "desc.label = \"%.*s_shader\";\n", STR_ARG(p->name));
    l_open(g, "switch (backend) {\n");
    for (int si = 0; si < SLANG_NUM; si++) {
        slang_t sl = (slang_t)si;
        if (!(d->slangs & SLANG_BIT(sl))) {
            continue;
        }
        l_open(g, "%s => {\n", out_enum(g, out_backend_name(sl)));
        out_gen_desc_fields(g, p, sl);
        l_close(g, "},\n");
    }
    l(g, "else => {},\n");
    l_close(g, "}\n");
    l(g, "return desc;\n");
    l_close(g, "}\n");
}

// --- reflection functions ---

// "pub fn <prog><Name>(<params>) ?<ret> {"
static void refl_func_begin(gen_t* g, str_t prog, const char* name, const char* params, const char* ret) {
    l_open(g, "pub fn %.*s%s(%s) ?%s {\n", STR_ARG(out_camel_case(g->a, prog)), name, params, ret);
}

static void refl_func_end(gen_t* g, bool any, const char* param) {
    if (!any) {
        l(g, "_ = %s;\n", param);
    }
    l(g, "return null;\n");
    l_close(g, "}\n");
}

static void refl_case(gen_t* g, const char* var, str_t name, str_t ret) {
    l_open(g, "if (std.mem.eql(u8, %s, \"%.*s\")) {\n", var, STR_ARG(name));
    l(g, "return %.*s;\n", STR_ARG(ret));
    l_close(g, "}\n");
}

static str_t int_str(gen_t* g, int v) {
    return str_fmt(g->a, "%d", v);
}

// slot lookup by name: "<prog><Name>(<var>: []const u8) ?usize"
#define SLOT_FUNC(g, prog, fname, var, arr) do { \
    refl_func_begin(g, prog, fname, var ": []const u8", "usize"); \
    for (int i_ = 0; i_ < (arr).len; i_++) { \
        refl_case(g, var, (arr).items[i_].name, int_str(g, (arr).items[i_].slot)); \
    } \
    refl_func_end(g, (arr).len > 0, var); \
} while (0)

static void gen_refl_funcs(gen_t* g, const refl_program_t* p) {
    const refl_bindings_t* b = &p->bindings;
    refl_func_begin(g, p->name, "AttrSlot", "attr_name: []const u8", "usize");
    bool any = false;
    if (p->stages[STAGE_VS]) {
        for (int k = 0; k < REFL_MAX_ATTRS; k++) {
            const refl_attr_t* a = &p->stages[STAGE_VS]->inputs[k];
            if (a->slot >= 0) {
                refl_case(g, "attr_name", a->name, int_str(g, a->slot));
                any = true;
            }
        }
    }
    refl_func_end(g, any, "attr_name");
    SLOT_FUNC(g, p->name, "TextureSlot", "tex_name", b->textures);
    SLOT_FUNC(g, p->name, "SamplerSlot", "smp_name", b->samplers);
    SLOT_FUNC(g, p->name, "UniformBlockSlot", "ub_name", b->ubs);
    refl_func_begin(g, p->name, "UniformBlockSize", "ub_name: []const u8", "usize");
    for (int i = 0; i < b->ubs.len; i++) {
        str_t sn = out_struct_name(g, b->ubs.items[i].name);
        refl_case(g, "ub_name", b->ubs.items[i].name, str_fmt(g->a, "@sizeOf(%.*s)", STR_ARG(sn)));
    }
    refl_func_end(g, b->ubs.len > 0, "ub_name");
    // uniform offset and desc: ub_name and u_name
    bool any_u = false;
    refl_func_begin(g, p->name, "UniformOffset", "ub_name: []const u8, u_name: []const u8", "usize");
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (std.mem.eql(u8, ub_name, \"%.*s\")) {\n", STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            refl_case(g, "u_name", ub->layout.items[u].name, int_str(g, ub->layout.items[u].offset));
            any_u = true;
        }
        l_close(g, "}\n");
    }
    if (b->ubs.len == 0) {
        l(g, "_ = ub_name;\n");
    }
    refl_func_end(g, any_u, "u_name");
    refl_func_begin(g, p->name, "UniformDesc", "ub_name: []const u8, u_name: []const u8", "sg.GlslShaderUniform");
    for (int i = 0; i < b->ubs.len; i++) {
        const refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (std.mem.eql(u8, ub_name, \"%.*s\")) {\n", STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            const refl_type_t* it = &ub->layout.items[u];
            const char* ut = out_uniform_type(it);
            l_open(g, "if (std.mem.eql(u8, u_name, \"%.*s\")) {\n", STR_ARG(it->name));
            l(g, "var desc: sg.GlslShaderUniform = .{};\n");
            l(g, "desc.type = %s;\n", ut ? out_enum(g, ut) : "INVALID");
            l(g, "desc.array_count = %d;\n", it->array_count);
            l(g, "desc.glsl_name = \"%.*s\";\n", STR_ARG(it->name));
            l(g, "return desc;\n");
            l_close(g, "}\n");
        }
        l_close(g, "}\n");
    }
    if (b->ubs.len == 0) {
        l(g, "_ = ub_name;\n");
    }
    refl_func_end(g, any_u, "u_name");
    SLOT_FUNC(g, p->name, "StorageBufferSlot", "sbuf_name", b->sbufs);
    SLOT_FUNC(g, p->name, "StorageImageSlot", "simg_name", b->simgs);
}

str_t out_zig(arena_t* a, const out_desc_t* desc) {
    gen_t g;
    out_gen_init(&g, a, desc, OUT_LANG_ZIG);
    l(&g, "const sg = @import(\"sokol\").gfx;\n");
    l(&g, "const std = @import(\"std\");\n");
    for (int i = 0; i < desc->inp->headers.len; i++) {
        l(&g, "%.*s;\n", STR_ARG(desc->inp->headers.items[i]));
    }
    out_gen_header(&g);
    gen_consts(&g);
    gen_slot_consts(&g);
    for (int i = 0; i < desc->refl->bindings.ubs.len; i++) {
        gen_ub_decl(&g, &desc->refl->bindings.ubs.items[i]);
    }
    for (int i = 0; i < desc->refl->sbuf_structs.len; i++) {
        gen_sbuf_decl(&g, &desc->refl->sbuf_structs.items[i]);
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
    return sb_str(&g.sb);
}
