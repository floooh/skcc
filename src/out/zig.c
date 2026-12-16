// LLM maintained
// sokol Zig module writer (-f sokol_zig), as sokol-shdc generators/sokolzig.cc.
// The comment header, shader arrays and desc fields come from out/common.c.
#include "out/zig.h"
#include "out/common.h"

typedef out_gen_t zig_gen_t;

#define l out_l
#define l_open OUT_OPEN
#define l_close OUT_CLOSE

static void zig_gen_consts(zig_gen_t* g) {
    const _skcc_input_t* inp = g->d->inp;
    for (int i = 0; i < inp->consts.len; i++) {
        const _skcc_input_const_t* c = &inp->consts.items[i];
        if (c->type == _SKCC_CONST_TYPE_BOOL) {
            l(g, "pub const %.*s: bool = %s;\n", _SKCC_STR_ARG(c->name), c->value ? "true" : "false");
        } else {
            const char* t = (c->type == _SKCC_CONST_TYPE_UINT) ? "u32" : "i32";
            l(g, "pub const %.*s: %s = %lld;\n", _SKCC_STR_ARG(c->name), t, (long long)c->value);
        }
    }
}

static void zig_gen_slot_consts(zig_gen_t* g) {
    const _skcc_refl_t* r = g->d->refl;
    for (int i = 0; i < r->programs.len; i++) {
        const _skcc_refl_program_t* p = &r->programs.items[i];
        if (!p->stages[_SKCC_STAGE_VS]) {
            continue;
        }
        for (int k = 0; k < SKCC_MAX_VERTEX_ATTRIBUTES; k++) {
            const _skcc_refl_attr_t* a = &p->stages[_SKCC_STAGE_VS]->inputs[k];
            if (a->slot >= 0) {
                l(g, "pub const ATTR_%.*s_%.*s = %d;\n", _SKCC_STR_ARG(p->name), _SKCC_STR_ARG(a->name), a->slot);
            }
        }
    }
    const _skcc_refl_bindings_t* b = &r->bindings;
    for (int i = 0; i < b->ubs.len; i++) {
        l(g, "pub const UB_%.*s = %d;\n", _SKCC_STR_ARG(b->ubs.items[i].name), b->ubs.items[i].slot);
    }
    for (int i = 0; i < b->sbufs.len; i++) {
        l(g, "pub const VIEW_%.*s = %d;\n", _SKCC_STR_ARG(b->sbufs.items[i].name), b->sbufs.items[i].slot);
    }
    for (int i = 0; i < b->simgs.len; i++) {
        l(g, "pub const VIEW_%.*s = %d;\n", _SKCC_STR_ARG(b->simgs.items[i].name), b->simgs.items[i].slot);
    }
    for (int i = 0; i < b->textures.len; i++) {
        l(g, "pub const VIEW_%.*s = %d;\n", _SKCC_STR_ARG(b->textures.items[i].name), b->textures.items[i].slot);
    }
    for (int i = 0; i < b->samplers.len; i++) {
        l(g, "pub const SMP_%.*s = %d;\n", _SKCC_STR_ARG(b->samplers.items[i].name), b->samplers.items[i].slot);
    }
}

// " align(N)," after the first item at offset 0, else " align(1),"
static void align_suffix(zig_gen_t* g, int cur, int align) {
    _skcc_sb_printf(&g->sb, " align(%d),\n", (cur == 0) ? align : 1);
}

static void pad(zig_gen_t* g, int cur, int n) {
    l(g, "_pad_%d: [%d]u8 align(1) = undefined,\n", cur, n);
}

static void zig_gen_ub_decl(zig_gen_t* g, const _skcc_refl_ub_t* ub) {
    _skcc_str_t sn = out_struct_name(g, ub->name);
    l_open(g, "pub const %.*s = extern struct {\n", _SKCC_STR_ARG(sn));
    int cur = 0;
    for (int i = 0; i < ub->layout.num_items; i++) {
        const _skcc_refl_type_t* u = &ub->layout.items[i];
        if (u->offset > cur) {
            pad(g, cur, u->offset - cur);
            cur = u->offset;
        }
        const _skcc_input_ctype_t* ct = out_ctype(g, u);
        if (ct) {
            if (u->array_count == 0) {
                l(g, "%.*s: %.*s", _SKCC_STR_ARG(u->name), _SKCC_STR_ARG(ct->c_type));
            } else {
                l(g, "%.*s: [%d]%.*s", _SKCC_STR_ARG(u->name), u->array_count, _SKCC_STR_ARG(ct->c_type));
            }
        } else {
            const char* ut = out_uniform_type(u);
            const char* base = (u->base == _SKCC_REFL_BASE_INT) ? "i32" : "f32";
            int n = !ut ? 0 : (u->cols == 4) ? 16 : u->rows;
            if (u->array_count == 0) {
                if (!ut) {
                    l(g, "INVALID_UNIFORM_TYPE");
                } else if (n == 1) {
                    l(g, "%.*s: %s", _SKCC_STR_ARG(u->name), base);
                } else {
                    l(g, "%.*s: [%d]%s", _SKCC_STR_ARG(u->name), n, base);
                }
            } else if (ut && ((n == 4) || (n == 16))) {
                l(g, "%.*s: [%d][%d]%s", _SKCC_STR_ARG(u->name), u->array_count, n, base);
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

static void zig_gen_struct_interior(zig_gen_t* g, const _skcc_refl_type_t* st, int align, int pad_to) {
    int cur = 0;
    for (int i = 0; i < st->num_items; i++) {
        const _skcc_refl_type_t* it = &st->items[i];
        if (it->offset > cur) {
            pad(g, cur, it->offset - cur);
            cur = it->offset;
        }
        const _skcc_input_ctype_t* ct = out_ctype(g, it);
        if (it->base == _SKCC_REFL_BASE_STRUCT) {
            if (it->array_count == 0) {
                l_open(g, "%.*s: extern struct {\n", _SKCC_STR_ARG(it->name));
            } else {
                l_open(g, "%.*s: [%d]extern struct {\n", _SKCC_STR_ARG(it->name), it->array_count);
            }
            zig_gen_struct_interior(g, it, 1, it->size);
            l_close(g, "}");
        } else if (ct) {
            if (it->array_count == 0) {
                l(g, "%.*s: %.*s", _SKCC_STR_ARG(it->name), _SKCC_STR_ARG(ct->c_type));
            } else {
                l(g, "%.*s: [%d]%.*s", _SKCC_STR_ARG(it->name), it->array_count, _SKCC_STR_ARG(ct->c_type));
            }
        } else {
            const char* base = 0;
            int n = it->cols * it->rows;
            switch (it->base) {
                case _SKCC_REFL_BASE_BOOL:
                case _SKCC_REFL_BASE_INT: base = "i32"; break;
                case _SKCC_REFL_BASE_UINT: base = "u32"; break;
                case _SKCC_REFL_BASE_FLOAT: base = "f32"; break;
                case _SKCC_REFL_BASE_INT64: base = "i64"; n = 1; break;
                case _SKCC_REFL_BASE_UINT64: base = "u64"; n = 1; break;
                default: break;
            }
            _skcc_str_t arr = (it->array_count > 0) ? _skcc_str_fmt(g->a, "[%d]", it->array_count) : _SKCC_STR("");
            if (!base) {
                l(g, "INVALID_TYPE\n");
            } else if (n == 1) {
                l(g, "%.*s: %.*s%s", _SKCC_STR_ARG(it->name), _SKCC_STR_ARG(arr), base);
            } else {
                l(g, "%.*s: %.*s[%d]%s", _SKCC_STR_ARG(it->name), _SKCC_STR_ARG(arr), n, base);
            }
        }
        align_suffix(g, cur, align);
        cur += it->size;
    }
    if (cur < pad_to) {
        pad(g, cur, pad_to - cur);
    }
}

static void zig_gen_sbuf_decl(zig_gen_t* g, const _skcc_refl_type_t* st) {
    _skcc_str_t sn = out_struct_name(g, st->struct_name);
    l_open(g, "pub const %.*s = extern struct {\n", _SKCC_STR_ARG(sn));
    zig_gen_struct_interior(g, st, st->align, st->size);
    l_close(g, "};\n");
}

static void zig_gen_desc_func(zig_gen_t* g, const _skcc_refl_program_t* p) {
    const out_desc_t* d = g->d;
    _skcc_str_t fn = out_camel_case(g->a, p->name);
    l_open(g, "pub fn %.*sShaderDesc(backend: sg.Backend) sg.ShaderDesc {\n", _SKCC_STR_ARG(fn));
    l(g, "var desc: sg.ShaderDesc = .{};\n");
    l(g, "desc.label = \"%.*s_shader\";\n", _SKCC_STR_ARG(p->name));
    l_open(g, "switch (backend) {\n");
    for (int si = 0; si < SKCC_SLANG_NUM; si++) {
        skcc_slang_t sl = (skcc_slang_t)si;
        if (!(d->slangs & _SKCC_SLANG_BIT(sl))) {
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
static void zig_refl_func_begin(zig_gen_t* g, _skcc_str_t prog, const char* name, const char* params, const char* ret) {
    _skcc_str_t fn = out_camel_case(g->a, prog);
    l_open(g, "pub fn %.*s%s(%s) ?%s {\n", _SKCC_STR_ARG(fn), name, params, ret);
}

static void refl_func_end(zig_gen_t* g, bool any, const char* param) {
    if (!any) {
        l(g, "_ = %s;\n", param);
    }
    l(g, "return null;\n");
    l_close(g, "}\n");
}

static void zig_refl_case(zig_gen_t* g, const char* var, _skcc_str_t name, _skcc_str_t ret) {
    l_open(g, "if (std.mem.eql(u8, %s, \"%.*s\")) {\n", var, _SKCC_STR_ARG(name));
    l(g, "return %.*s;\n", _SKCC_STR_ARG(ret));
    l_close(g, "}\n");
}

static _skcc_str_t int_str(zig_gen_t* g, int v) {
    return _skcc_str_fmt(g->a, "%d", v);
}

// slot lookup by name: "<prog><Name>(<var>: []const u8) ?usize"
#define SLOT_FUNC(g, prog, fname, var, arr) do { \
    zig_refl_func_begin(g, prog, fname, var ": []const u8", "usize"); \
    for (int i_ = 0; i_ < (arr).len; i_++) { \
        zig_refl_case(g, var, (arr).items[i_].name, int_str(g, (arr).items[i_].slot)); \
    } \
    refl_func_end(g, (arr).len > 0, var); \
} while (0)

static void zig_gen_refl_funcs(zig_gen_t* g, const _skcc_refl_program_t* p) {
    const _skcc_refl_bindings_t* b = &p->bindings;
    zig_refl_func_begin(g, p->name, "AttrSlot", "attr_name: []const u8", "usize");
    bool any = false;
    if (p->stages[_SKCC_STAGE_VS]) {
        for (int k = 0; k < SKCC_MAX_VERTEX_ATTRIBUTES; k++) {
            const _skcc_refl_attr_t* a = &p->stages[_SKCC_STAGE_VS]->inputs[k];
            if (a->slot >= 0) {
                zig_refl_case(g, "attr_name", a->name, int_str(g, a->slot));
                any = true;
            }
        }
    }
    refl_func_end(g, any, "attr_name");
    SLOT_FUNC(g, p->name, "TextureSlot", "tex_name", b->textures);
    SLOT_FUNC(g, p->name, "SamplerSlot", "smp_name", b->samplers);
    SLOT_FUNC(g, p->name, "UniformBlockSlot", "ub_name", b->ubs);
    zig_refl_func_begin(g, p->name, "UniformBlockSize", "ub_name: []const u8", "usize");
    for (int i = 0; i < b->ubs.len; i++) {
        _skcc_str_t sn = out_struct_name(g, b->ubs.items[i].name);
        zig_refl_case(g, "ub_name", b->ubs.items[i].name, _skcc_str_fmt(g->a, "@sizeOf(%.*s)", _SKCC_STR_ARG(sn)));
    }
    refl_func_end(g, b->ubs.len > 0, "ub_name");
    // uniform offset and desc: ub_name and u_name
    bool any_u = false;
    zig_refl_func_begin(g, p->name, "UniformOffset", "ub_name: []const u8, u_name: []const u8", "usize");
    for (int i = 0; i < b->ubs.len; i++) {
        const _skcc_refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (std.mem.eql(u8, ub_name, \"%.*s\")) {\n", _SKCC_STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            zig_refl_case(g, "u_name", ub->layout.items[u].name, int_str(g, ub->layout.items[u].offset));
            any_u = true;
        }
        l_close(g, "}\n");
    }
    if (b->ubs.len == 0) {
        l(g, "_ = ub_name;\n");
    }
    refl_func_end(g, any_u, "u_name");
    zig_refl_func_begin(g, p->name, "UniformDesc", "ub_name: []const u8, u_name: []const u8", "sg.GlslShaderUniform");
    for (int i = 0; i < b->ubs.len; i++) {
        const _skcc_refl_ub_t* ub = &b->ubs.items[i];
        l_open(g, "if (std.mem.eql(u8, ub_name, \"%.*s\")) {\n", _SKCC_STR_ARG(ub->name));
        for (int u = 0; u < ub->layout.num_items; u++) {
            const _skcc_refl_type_t* it = &ub->layout.items[u];
            const char* ut = out_uniform_type(it);
            l_open(g, "if (std.mem.eql(u8, u_name, \"%.*s\")) {\n", _SKCC_STR_ARG(it->name));
            l(g, "var desc: sg.GlslShaderUniform = .{};\n");
            l(g, "desc.type = %s;\n", ut ? out_enum(g, ut) : "INVALID");
            l(g, "desc.array_count = %d;\n", it->array_count);
            l(g, "desc.glsl_name = \"%.*s\";\n", _SKCC_STR_ARG(it->name));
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

_skcc_str_t out_zig(_skcc_arena_t* a, const out_desc_t* desc) {
    zig_gen_t g;
    out_gen_init(&g, a, desc, OUT_LANG_ZIG);
    l(&g, "const sg = @import(\"sokol\").gfx;\n");
    l(&g, "const std = @import(\"std\");\n");
    for (int i = 0; i < desc->inp->headers.len; i++) {
        l(&g, "%.*s;\n", _SKCC_STR_ARG(desc->inp->headers.items[i]));
    }
    out_gen_header(&g);
    zig_gen_consts(&g);
    zig_gen_slot_consts(&g);
    for (int i = 0; i < desc->refl->bindings.ubs.len; i++) {
        zig_gen_ub_decl(&g, &desc->refl->bindings.ubs.items[i]);
    }
    for (int i = 0; i < desc->refl->sbuf_structs.len; i++) {
        zig_gen_sbuf_decl(&g, &desc->refl->sbuf_structs.items[i]);
    }
    out_gen_shader_arrays(&g);
    for (int i = 0; i < desc->refl->programs.len; i++) {
        zig_gen_desc_func(&g, &desc->refl->programs.items[i]);
    }
    if (desc->reflection) {
        for (int i = 0; i < desc->refl->programs.len; i++) {
            zig_gen_refl_funcs(&g, &desc->refl->programs.items[i]);
        }
    }
    return _skcc_sb_str(&g.sb);
}

// unity build: the line writer macros are local to this file
#undef l
#undef l_open
#undef l_close
