// LLM maintained
// YAML reflection writer (-f bare_yaml): the bare files and a reflection
// file with the keys of sokol-shdc generators/yaml.cc.
#include "out/yaml.h"
#include "out/bare.h"
#include <stdarg.h>
#include <string.h>

typedef struct {
    _skcc_strbuf_t sb;
    int indent;
} yw_t;

static void y(yw_t* w, const char* fmt, ...) {
    for (int i = 0; i < w->indent; i++) {
        _skcc_sb_putc(&w->sb, ' ');
    }
    va_list args;
    va_start(args, fmt);
    _skcc_sb_vprintf(&w->sb, fmt, args);
    va_end(args);
    _skcc_sb_putc(&w->sb, '\n');
}

#define y_open(w, ...) do { y(w, __VA_ARGS__); (w)->indent += 2; } while (0)
#define y_close(w) do { (w)->indent -= 2; } while (0)

static const char* stage_str(_skcc_stage_t s) {
    static const char* names[_SKCC_STAGE_NUM] = { "vertex", "fragment", "compute" };
    return names[s];
}

static const char* yaml_bool_str(bool b) {
    return b ? "true" : "false";
}

static const char* base_str(_skcc_refl_base_t b) {
    switch (b) {
        case _SKCC_REFL_BASE_BOOL: return "Bool";
        case _SKCC_REFL_BASE_INT: return "Int";
        case _SKCC_REFL_BASE_UINT: return "UInt";
        case _SKCC_REFL_BASE_FLOAT: return "Float";
        case _SKCC_REFL_BASE_INT64: return "Int64";
        case _SKCC_REFL_BASE_UINT64: return "UInt64";
        default: return "INVALID";
    }
}

static const char* type_str(const _skcc_refl_type_t* t) {
    return (t->base == _SKCC_REFL_BASE_STRUCT) ? "INVALID" : _skcc_refl_type_glsl(t);
}

static const char* image_type_str(_skcc_refl_image_type_t t) {
    switch (t) {
        case _SKCC_REFL_IMAGE_2D: return "2d";
        case _SKCC_REFL_IMAGE_CUBE: return "cube";
        case _SKCC_REFL_IMAGE_3D: return "3d";
        case _SKCC_REFL_IMAGE_ARRAY: return "array";
        default: return "invalid";
    }
}

static const char* sample_type_str(_skcc_sample_type_t t) {
    switch (t) {
        case _SKCC_SAMPLE_TYPE_FLOAT: return "float";
        case _SKCC_SAMPLE_TYPE_DEPTH: return "depth";
        case _SKCC_SAMPLE_TYPE_SINT: return "sint";
        case _SKCC_SAMPLE_TYPE_UINT: return "uint";
        case _SKCC_SAMPLE_TYPE_UNFILTERABLE_FLOAT: return "unfilterable_float";
        default: return "invalid";
    }
}

static const char* sampler_type_str(_skcc_sampler_type_t t) {
    switch (t) {
        case _SKCC_SAMPLER_TYPE_FILTERING: return "filtering";
        case _SKCC_SAMPLER_TYPE_COMPARISON: return "comparison";
        case _SKCC_SAMPLER_TYPE_NONFILTERING: return "nonfiltering";
        default: return "invalid";
    }
}

// "RGBA8" from SG_PIXELFORMAT_RGBA8
static const char* pixel_format_str(uint32_t format) {
    const char* n = _skcc_refl_pixel_format_name(format);
    return n ? (n + strlen("SG_PIXELFORMAT_")) : "INVALID";
}

static void gen_func(yw_t* w, _skcc_arena_t* a, const out_desc_t* d, const _skcc_refl_program_t* p, _skcc_slang_t sl, _skcc_stage_t st) {
    static const char* keys[_SKCC_STAGE_NUM] = { "vertex_func", "fragment_func", "compute_func" };
    y_open(w, "%s:", keys[st]);
    _skcc_str_t path = out_bare_path(a, d, p, sl, st);
    y(w, "path: %.*s", _SKCC_STR_ARG(path));
    bool spirv = (_skcc_slang_family(sl) == _SKCC_FAMILY_SPIRV);
    y(w, "is_binary: %s", yaml_bool_str(spirv || (out_binary(d, sl, p->stages[st]->snippet).len > 0)));
    y(w, "entry_point: %s", _skcc_entry_name(sl));
    const char* tgt = _skcc_hlsl_target(sl, st);
    if (tgt) {
        y(w, "d3d11_target: %s", tgt);
    }
    y_close(w);
}

static void gen_attrs(yw_t* w, const out_desc_t* d, const _skcc_refl_stage_t* vs, _skcc_family_t fam) {
    bool any = false;
    for (int k = 0; k < _SKCC_REFL_MAX_ATTRS; k++) {
        any |= (vs->inputs[k].slot >= 0);
    }
    if (!any) {
        return;
    }
    y_open(w, "attrs:");
    for (int k = 0; k < _SKCC_REFL_MAX_ATTRS; k++) {
        const _skcc_refl_attr_t* at = &vs->inputs[k];
        if (at->slot < 0) {
            continue;
        }
        y_open(w, "-");
        y(w, "slot: %d", at->slot);
        y(w, "type: %s", type_str(&at->type));
        y(w, "base_type: %s", base_str(at->type.base));
        if (d->reflection) {
            y(w, "name: %.*s", _SKCC_STR_ARG(at->name));
        }
        if (fam == _SKCC_FAMILY_GLSL) {
            y(w, "glsl_name: %.*s", _SKCC_STR_ARG(at->name));
        } else if (fam == _SKCC_FAMILY_HLSL) {
            y(w, "hlsl_sem_name: TEXCOORD");
            y(w, "hlsl_sem_index: %d", at->slot);
        }
        y_close(w);
    }
    y_close(w);
}

static void gen_ub(yw_t* w, const out_desc_t* d, const _skcc_refl_program_t* p, const _skcc_refl_ub_t* ub, _skcc_slang_t sl) {
    const _skcc_family_t fam = _skcc_slang_family(sl);
    const int size = (ub->layout.size + 15) & ~15;
    y_open(w, "-");
    y(w, "slot: %d", ub->slot);
    y(w, "stage: %s", stage_str(ub->stage));
    y(w, "size: %d", size);
    y(w, "struct_name: %.*s", _SKCC_STR_ARG(ub->name));
    _skcc_str_t inst = out_ub_inst_name(d, p, ub, sl);
    y(w, "inst_name: %.*s", _SKCC_STR_ARG(inst));
    switch (fam) {
        case _SKCC_FAMILY_HLSL: y(w, "hlsl_register_b_n: %d", ub->bind.hlsl_b); break;
        case _SKCC_FAMILY_MSL: y(w, "msl_buffer_n: %d", ub->bind.msl_buffer); break;
        case _SKCC_FAMILY_WGSL: y(w, "wgsl_group0_binding_n: %d", ub->bind.wgsl_binding); break;
        case _SKCC_FAMILY_SPIRV: y(w, "spirv_set0_binding_n: %d", ub->bind.spirv_binding); break;
        case _SKCC_FAMILY_GLSL:
            y_open(w, "glsl_uniforms:");
            if (ub->flattened && (ub->layout.num_items > 0)) {
                const _skcc_refl_base_t b = ub->layout.items[0].base;
                y_open(w, "-");
                y(w, "type: %s", (b == _SKCC_REFL_BASE_FLOAT) ? "vec4" : (b == _SKCC_REFL_BASE_INT) ? "ivec4" : "INVALID");
                y(w, "array_count: %d", size / 16);
                y(w, "offset: 0");
                y(w, "glsl_name: %.*s", _SKCC_STR_ARG(ub->name));
                y_close(w);
            } else {
                for (int i = 0; i < ub->layout.num_items; i++) {
                    const _skcc_refl_type_t* it = &ub->layout.items[i];
                    y_open(w, "-");
                    y(w, "type: %s", type_str(it));
                    y(w, "array_count: %d", it->array_count);
                    y(w, "offset: %d", it->offset);
                    y(w, "glsl_name: %.*s", _SKCC_STR_ARG(it->name));
                    y_close(w);
                }
            }
            y_close(w);
            break;
        default: break;
    }
    if (d->reflection) {
        y_open(w, "members:");
        for (int i = 0; i < ub->layout.num_items; i++) {
            const _skcc_refl_type_t* it = &ub->layout.items[i];
            y_open(w, "-");
            y(w, "name: %.*s", _SKCC_STR_ARG(it->name));
            y(w, "type: %s", type_str(it));
            y(w, "array_count: %d", it->array_count);
            y(w, "offset: %d", it->offset);
            y_close(w);
        }
        y_close(w);
    }
    y_close(w);
}

// binding of a texture, storage buffer, storage image or sampler in group 1 / set 1
static void gen_view_binding(yw_t* w, _skcc_family_t fam, int hlsl, const char* hlsl_key, int msl, const char* msl_key, int wgsl, int spirv, int glsl) {
    switch (fam) {
        case _SKCC_FAMILY_HLSL: y(w, "%s: %d", hlsl_key, hlsl); break;
        case _SKCC_FAMILY_MSL: y(w, "%s: %d", msl_key, msl); break;
        case _SKCC_FAMILY_WGSL: y(w, "wgsl_group1_binding_n: %d", wgsl); break;
        case _SKCC_FAMILY_SPIRV: y(w, "spirv_set1_binding_n: %d", spirv); break;
        case _SKCC_FAMILY_GLSL:
            if (glsl >= 0) {
                y(w, "glsl_binding_n: %d", glsl);
            }
            break;
        default: break;
    }
}

static void gen_views(yw_t* w, const _skcc_refl_bindings_t* b, _skcc_family_t fam) {
    if ((b->textures.len + b->sbufs.len + b->simgs.len) == 0) {
        return;
    }
    y_open(w, "views:");
    for (int slot = 0; slot < _SKCC_REFL_MAX_VIEWS; slot++) {
        for (int i = 0; i < b->textures.len; i++) {
            const _skcc_refl_texture_t* t = &b->textures.items[i];
            if (t->slot != slot) {
                continue;
            }
            y_open(w, "-");
            y_open(w, "texture:");
            y(w, "slot: %d", t->slot);
            y(w, "stage: %s", stage_str(t->stage));
            y(w, "name: %.*s", _SKCC_STR_ARG(t->name));
            y(w, "multisampled: %s", yaml_bool_str(t->multisampled));
            y(w, "type: %s", image_type_str(t->type));
            y(w, "sample_type: %s", sample_type_str(t->sample_type));
            gen_view_binding(w, fam, t->bind.hlsl_t, "hlsl_register_t_n", t->bind.msl_texture, "msl_texture_n", t->bind.wgsl_binding, t->bind.spirv_binding, -1);
            y_close(w);
            y_close(w);
        }
        for (int i = 0; i < b->sbufs.len; i++) {
            const _skcc_refl_sbuf_t* s = &b->sbufs.items[i];
            if (s->slot != slot) {
                continue;
            }
            y_open(w, "-");
            y_open(w, "storage_buffer:");
            y(w, "slot: %d", s->slot);
            y(w, "stage: %s", stage_str(s->stage));
            y(w, "size: %d", s->layout.size);
            y(w, "align: %d", s->layout.align);
            y(w, "struct_name: %.*s", _SKCC_STR_ARG(s->name));
            y(w, "inst_name: %.*s", _SKCC_STR_ARG(s->inst_name));
            _skcc_str_t inner = (s->layout.num_items > 0) ? s->layout.items[0].struct_name : _SKCC_STR("");
            y(w, "inner_struct_name: %.*s", _SKCC_STR_ARG(inner));
            y(w, "readonly: %s", yaml_bool_str(s->readonly));
            if (fam == _SKCC_FAMILY_HLSL) {
                if (s->bind.hlsl_t >= 0) {
                    y(w, "hlsl_register_t_n: %d", s->bind.hlsl_t);
                }
                if (s->bind.hlsl_u >= 0) {
                    y(w, "hlsl_register_u_n: %d", s->bind.hlsl_u);
                }
            } else {
                gen_view_binding(w, fam, 0, 0, s->bind.msl_buffer, "msl_buffer_n", s->bind.wgsl_binding, s->bind.spirv_binding, s->bind.glsl_binding);
            }
            y_close(w);
            y_close(w);
        }
        for (int i = 0; i < b->simgs.len; i++) {
            const _skcc_refl_simg_t* s = &b->simgs.items[i];
            if (s->slot != slot) {
                continue;
            }
            y_open(w, "-");
            y_open(w, "storage_image:");
            y(w, "slot: %d", s->slot);
            y(w, "stage: %s", stage_str(s->stage));
            y(w, "name: %.*s", _SKCC_STR_ARG(s->name));
            y(w, "type: %s", image_type_str(s->type));
            y(w, "access_format: %s", pixel_format_str(s->format));
            y(w, "writeonly: %s", yaml_bool_str(s->writeonly));
            gen_view_binding(w, fam, s->bind.hlsl_u, "hlsl_register_u_n", s->bind.msl_texture, "msl_texture_n", s->bind.wgsl_binding, s->bind.spirv_binding,
                s->bind.glsl_binding);
            y_close(w);
            y_close(w);
        }
    }
    y_close(w);
}

static void gen_samplers(yw_t* w, const _skcc_refl_bindings_t* b, _skcc_family_t fam) {
    if (b->samplers.len == 0) {
        return;
    }
    y_open(w, "samplers:");
    for (int i = 0; i < b->samplers.len; i++) {
        const _skcc_refl_sampler_t* s = &b->samplers.items[i];
        y_open(w, "-");
        y(w, "slot: %d", s->slot);
        y(w, "stage: %s", stage_str(s->stage));
        y(w, "name: %.*s", _SKCC_STR_ARG(s->name));
        y(w, "sampler_type: %s", sampler_type_str(s->type));
        gen_view_binding(w, fam, s->bind.hlsl_s, "hlsl_register_s_n", s->bind.msl_sampler, "msl_sampler_n", s->bind.wgsl_binding, s->bind.spirv_binding, -1);
        y_close(w);
    }
    y_close(w);
}

static void gen_pairs(yw_t* w, const _skcc_refl_bindings_t* b, _skcc_family_t fam) {
    if (b->pairs.len == 0) {
        return;
    }
    y_open(w, "texture_sampler_pairs:");
    for (int i = 0; i < b->pairs.len; i++) {
        const _skcc_refl_pair_t* tp = &b->pairs.items[i];
        y_open(w, "-");
        y(w, "slot: %d", tp->slot);
        y(w, "stage: %s", stage_str(tp->stage));
        y(w, "name: %.*s", _SKCC_STR_ARG(tp->name));
        y(w, "view_name: %.*s", _SKCC_STR_ARG(tp->tex_name));
        y(w, "sampler_name: %.*s", _SKCC_STR_ARG(tp->smp_name));
        y(w, "view_slot: %d", _skcc_view_slot(b, tp->tex_name));
        y(w, "sampler_slot: %d", _skcc_sampler_slot(b, tp->smp_name));
        if (fam == _SKCC_FAMILY_GLSL) {
            y(w, "glsl_name: %.*s", _SKCC_STR_ARG(tp->name));
        }
        y_close(w);
    }
    y_close(w);
}

static void gen_program(yw_t* w, _skcc_arena_t* a, const out_desc_t* d, const _skcc_refl_program_t* p, _skcc_slang_t sl) {
    const _skcc_family_t fam = _skcc_slang_family(sl);
    const _skcc_refl_bindings_t* b = &p->bindings;
    y_open(w, "-");
    y(w, "name: %.*s", _SKCC_STR_ARG(p->name));
    for (int s = 0; s < _SKCC_STAGE_NUM; s++) {
        if (p->stages[s]) {
            gen_func(w, a, d, p, sl, (_skcc_stage_t)s);
        }
    }
    const _skcc_refl_stage_t* cs = p->stages[_SKCC_STAGE_CS];
    if ((fam == _SKCC_FAMILY_MSL) && cs) {
        y_open(w, "mtl_threads_per_threadgroup:");
        y(w, "x: %d", cs->wg_size[0]);
        y(w, "y: %d", cs->wg_size[1]);
        y(w, "z: %d", cs->wg_size[2]);
        y_close(w);
    }
    if (p->stages[_SKCC_STAGE_VS]) {
        gen_attrs(w, d, p->stages[_SKCC_STAGE_VS], fam);
    }
    if (b->ubs.len > 0) {
        y_open(w, "uniform_blocks:");
        for (int i = 0; i < b->ubs.len; i++) {
            gen_ub(w, d, p, &b->ubs.items[i], sl);
        }
        y_close(w);
    }
    gen_views(w, b, fam);
    gen_samplers(w, b, fam);
    gen_pairs(w, b, fam);
    y_close(w);
}

_skcc_str_t out_yaml(_skcc_arena_t* a, const out_desc_t* desc) {
    yw_t w = {0};
    _skcc_sb_init(&w.sb, a);
    y_open(&w, "shaders:");
    for (int si = 0; si < _SKCC_SLANG_NUM; si++) {
        const _skcc_slang_t sl = (_skcc_slang_t)si;
        if (!(desc->slangs & _SKCC_SLANG_BIT(sl))) {
            continue;
        }
        y_open(&w, "-");
        y(&w, "slang: %s", _skcc_slang_name(sl));
        y_open(&w, "programs:");
        for (int i = 0; i < desc->refl->programs.len; i++) {
            gen_program(&w, a, desc, &desc->refl->programs.items[i], sl);
        }
        y_close(&w);
        y_close(&w);
    }
    y_close(&w);
    const _skcc_input_t* inp = desc->inp;
    if (inp->consts.len > 0) {
        static const char* types[] = { "int", "uint", "bool" };
        y_open(&w, "consts:");
        for (int i = 0; i < inp->consts.len; i++) {
            const _skcc_input_const_t* c = &inp->consts.items[i];
            y_open(&w, "-");
            y(&w, "name: %.*s", _SKCC_STR_ARG(c->name));
            y(&w, "type: %s", types[c->type]);
            if (c->type == _SKCC_CONST_TYPE_BOOL) {
                y(&w, "value: %s", yaml_bool_str(c->value != 0));
            } else {
                y(&w, "value: %lld", (long long)c->value);
            }
            y_close(&w);
        }
        y_close(&w);
    }
    return _skcc_sb_str(&w.sb);
}

bool out_bare_yaml(_skcc_arena_t* a, _skcc_diag_t* d, const out_desc_t* desc) {
    if (!out_bare(a, d, desc)) {
        return false;
    }
    _skcc_str_t text = out_yaml(a, desc);
    _skcc_str_t prefix = out_prefix(a, desc);
    _skcc_str_t path = _skcc_str_fmt(a, "%.*s_%.*sreflection.yaml", _SKCC_STR_ARG(desc->output_path), _SKCC_STR_ARG(prefix));
    if (!fs_write_file(path, text.ptr, (size_t)text.len)) {
        _skcc_src_loc_t loc = { .file = _SKCC_DIAG_FILE_SKCC };
        _skcc_diag_error(d, loc, "can't write file '%.*s'", _SKCC_STR_ARG(path));
        return false;
    }
    return true;
}
