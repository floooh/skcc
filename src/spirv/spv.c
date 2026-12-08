// LLM maintained
#include "spirv/spv.h"
#include <stdio.h>

typedef struct {
    uint16_t op;
    uint8_t res;
    const char* name;
    const char* pat;
} op_info_t;

static const op_info_t op_infos[] = {
#define SPV_OP_INFO(e, name, value, res, pat) { value, res, "Op" #name, pat },
    SPV_OPCODES(SPV_OP_INFO)
#undef SPV_OP_INFO
};

static const op_info_t* op_info(uint16_t op) {
    for (int i = 0; i < SKCC_COUNTOF(op_infos); i++) {
        if (op_infos[i].op == op) {
            return &op_infos[i];
        }
    }
    return 0;
}

const char* spv_op_name(uint16_t op) {
    const op_info_t* info = op_info(op);
    return info ? info->name : "Op?";
}

int spv_op_result_kind(uint16_t op) {
    const op_info_t* info = op_info(op);
    return info ? info->res : -1;
}

// --- module, ids, lists ---

void spv_init(spv_module_t* m, arena_t* a) {
    memset(m, 0, sizeof(*m));
    m->arena = a;
    m->version = SPV_VERSION_1_0;
    m->generator = SPV_GENERATOR;
    m->bound = 1;
    arr_push(a, &m->defs, (spv_inst_t*)0);
}

uint32_t spv_new_id(spv_module_t* m) {
    arr_push(m->arena, &m->defs, (spv_inst_t*)0);
    return m->bound++;
}

spv_inst_t* spv_def(const spv_module_t* m, uint32_t id) {
    return (id < (uint32_t)m->defs.len) ? m->defs.items[id] : 0;
}

spv_inst_t* spv_new_inst(spv_module_t* m, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops) {
    spv_inst_t* inst = ARENA_NEW(m->arena, spv_inst_t);
    inst->op = op;
    inst->type = type;
    inst->id = id;
    inst->num_ops = num_ops;
    if (num_ops > 0) {
        inst->ops = ARENA_NEW_N(m->arena, uint32_t, num_ops);
        memcpy(inst->ops, ops, sizeof(uint32_t) * (size_t)num_ops);
    }
    if (id != 0) {
        SKCC_ASSERT(id < (uint32_t)m->defs.len);
        m->defs.items[id] = inst;
    }
    return inst;
}

void spv_list_append(spv_list_t* l, spv_inst_t* inst) {
    inst->prev = l->last;
    inst->next = 0;
    if (l->last) {
        l->last->next = inst;
    } else {
        l->first = inst;
    }
    l->last = inst;
}

void spv_list_prepend(spv_list_t* l, spv_inst_t* inst) {
    if (l->first) {
        spv_list_insert_before(l, l->first, inst);
    } else {
        spv_list_append(l, inst);
    }
}

void spv_list_insert_before(spv_list_t* l, spv_inst_t* before, spv_inst_t* inst) {
    inst->next = before;
    inst->prev = before->prev;
    if (before->prev) {
        before->prev->next = inst;
    } else {
        l->first = inst;
    }
    before->prev = inst;
}

void spv_list_remove(spv_list_t* l, spv_inst_t* inst) {
    if (inst->prev) {
        inst->prev->next = inst->next;
    } else {
        l->first = inst->next;
    }
    if (inst->next) {
        inst->next->prev = inst->prev;
    } else {
        l->last = inst->prev;
    }
    inst->prev = inst->next = 0;
}

spv_inst_t* spv_add(spv_module_t* m, spv_section_t sec, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops) {
    spv_inst_t* inst = spv_new_inst(m, op, type, id, ops, num_ops);
    spv_list_append(&m->sections[sec], inst);
    return inst;
}

void spv_put_str(arena_t* a, spv_words_t* w, str_t s) {
    int n = s.len / 4 + 1;
    for (int i = 0; i < n; i++) {
        uint32_t word = 0;
        for (int k = 0; k < 4; k++) {
            int idx = i * 4 + k;
            uint32_t ch = (idx < s.len) ? (uint8_t)s.ptr[idx] : 0;
            word |= ch << (8 * k);
        }
        arr_push(a, w, word);
    }
}

// --- module level instructions ---

void spv_capability(spv_module_t* m, spv_capability_t cap) {
    for (spv_inst_t* i = m->sections[SPV_SEC_CAPABILITY].first; i; i = i->next) {
        if (i->ops[0] == (uint32_t)cap) {
            return;
        }
    }
    uint32_t op = (uint32_t)cap;
    spv_add(m, SPV_SEC_CAPABILITY, SPV_OP_CAPABILITY, 0, 0, &op, 1);
}

uint32_t spv_glsl_ext(spv_module_t* m) {
    if (m->glsl_ext == 0) {
        spv_words_t w = { 0 };
        spv_put_str(m->arena, &w, STR("GLSL.std.450"));
        m->glsl_ext = spv_new_id(m);
        spv_add(m, SPV_SEC_EXT_INST_IMPORT, SPV_OP_EXT_INST_IMPORT, 0, m->glsl_ext, w.items, w.len);
    }
    return m->glsl_ext;
}

void spv_name(spv_module_t* m, uint32_t id, str_t name) {
    if (name.len == 0) {
        return;
    }
    spv_words_t w = { 0 };
    arr_push(m->arena, &w, id);
    spv_put_str(m->arena, &w, name);
    spv_add(m, SPV_SEC_DEBUG, SPV_OP_NAME, 0, 0, w.items, w.len);
}

void spv_member_name(spv_module_t* m, uint32_t id, int member, str_t name) {
    spv_words_t w = { 0 };
    arr_push(m->arena, &w, id);
    arr_push(m->arena, &w, (uint32_t)member);
    spv_put_str(m->arena, &w, name);
    spv_add(m, SPV_SEC_DEBUG, SPV_OP_MEMBER_NAME, 0, 0, w.items, w.len);
}

void spv_decorate(spv_module_t* m, uint32_t id, spv_decoration_t deco, const uint32_t* lits, int num_lits) {
    uint32_t ops[8] = { id, (uint32_t)deco };
    SKCC_ASSERT(num_lits <= 6);
    for (int i = 0; i < num_lits; i++) {
        ops[2 + i] = lits[i];
    }
    spv_add(m, SPV_SEC_ANNOTATION, SPV_OP_DECORATE, 0, 0, ops, 2 + num_lits);
}

void spv_decorate1(spv_module_t* m, uint32_t id, spv_decoration_t deco, uint32_t lit) {
    spv_decorate(m, id, deco, &lit, 1);
}

void spv_member_decorate(spv_module_t* m, uint32_t id, int member, spv_decoration_t deco, const uint32_t* lits, int num_lits) {
    uint32_t ops[8] = { id, (uint32_t)member, (uint32_t)deco };
    SKCC_ASSERT(num_lits <= 5);
    for (int i = 0; i < num_lits; i++) {
        ops[3 + i] = lits[i];
    }
    spv_add(m, SPV_SEC_ANNOTATION, SPV_OP_MEMBER_DECORATE, 0, 0, ops, 3 + num_lits);
}

// --- types and constants ---

static uint32_t find_global(spv_module_t* m, uint16_t op, uint32_t type, const uint32_t* ops, int num_ops) {
    for (spv_inst_t* i = m->sections[SPV_SEC_GLOBALS].first; i; i = i->next) {
        if ((i->op == op) && (i->type == type) && (i->num_ops == num_ops) && !(i->flags & SPV_INST_DISTINCT) &&
            ((num_ops == 0) || (memcmp(i->ops, ops, sizeof(uint32_t) * (size_t)num_ops) == 0))) {
            return i->id;
        }
    }
    return 0;
}

uint32_t spv_type(spv_module_t* m, uint16_t op, const uint32_t* ops, int num_ops) {
    uint32_t id = find_global(m, op, 0, ops, num_ops);
    if (id == 0) {
        id = spv_new_id(m);
        spv_add(m, SPV_SEC_GLOBALS, op, 0, id, ops, num_ops);
    }
    return id;
}

uint32_t spv_type_distinct(spv_module_t* m, uint16_t op, const uint32_t* ops, int num_ops) {
    uint32_t id = spv_new_id(m);
    spv_inst_t* inst = spv_add(m, SPV_SEC_GLOBALS, op, 0, id, ops, num_ops);
    inst->flags |= SPV_INST_DISTINCT;
    return id;
}

uint32_t spv_type_void(spv_module_t* m) {
    return spv_type(m, SPV_OP_TYPE_VOID, 0, 0);
}

uint32_t spv_type_bool(spv_module_t* m) {
    return spv_type(m, SPV_OP_TYPE_BOOL, 0, 0);
}

uint32_t spv_type_int(spv_module_t* m, bool is_signed) {
    uint32_t ops[2] = { 32, is_signed ? 1u : 0u };
    return spv_type(m, SPV_OP_TYPE_INT, ops, 2);
}

uint32_t spv_type_float(spv_module_t* m, int width) {
    uint32_t op = (uint32_t)width;
    if (width == 64) {
        spv_capability(m, SPV_CAP_FLOAT64);
    }
    return spv_type(m, SPV_OP_TYPE_FLOAT, &op, 1);
}

uint32_t spv_type_vector(spv_module_t* m, uint32_t elem, int n) {
    uint32_t ops[2] = { elem, (uint32_t)n };
    return spv_type(m, SPV_OP_TYPE_VECTOR, ops, 2);
}

uint32_t spv_type_pointer(spv_module_t* m, spv_storage_class_t sc, uint32_t type) {
    uint32_t ops[2] = { (uint32_t)sc, type };
    return spv_type(m, SPV_OP_TYPE_POINTER, ops, 2);
}

uint32_t spv_constant(spv_module_t* m, uint16_t op, uint32_t type, const uint32_t* ops, int num_ops) {
    uint32_t id = find_global(m, op, type, ops, num_ops);
    if (id == 0) {
        id = spv_new_id(m);
        spv_add(m, SPV_SEC_GLOBALS, op, type, id, ops, num_ops);
    }
    return id;
}

uint32_t spv_const_int(spv_module_t* m, int32_t v) {
    uint32_t w = (uint32_t)v;
    return spv_constant(m, SPV_OP_CONSTANT, spv_type_int(m, true), &w, 1);
}

uint32_t spv_const_uint(spv_module_t* m, uint32_t v) {
    return spv_constant(m, SPV_OP_CONSTANT, spv_type_int(m, false), &v, 1);
}

uint32_t spv_const_float(spv_module_t* m, float v) {
    uint32_t w;
    memcpy(&w, &v, 4);
    return spv_constant(m, SPV_OP_CONSTANT, spv_type_float(m, 32), &w, 1);
}

uint32_t spv_const_bool(spv_module_t* m, bool v) {
    return spv_constant(m, v ? SPV_OP_CONSTANT_TRUE : SPV_OP_CONSTANT_FALSE, spv_type_bool(m), 0, 0);
}

uint32_t spv_global_var(spv_module_t* m, uint32_t ptr_type, spv_storage_class_t sc, uint32_t init) {
    uint32_t id = spv_new_id(m);
    uint32_t ops[2] = { (uint32_t)sc, init };
    spv_add(m, SPV_SEC_GLOBALS, SPV_OP_VARIABLE, ptr_type, id, ops, (init != 0) ? 2 : 1);
    return id;
}

// --- functions and blocks ---

spv_func_t* spv_func_new(spv_module_t* m, uint32_t ret_type, uint32_t func_type, uint32_t id) {
    spv_func_t* f = ARENA_NEW(m->arena, spv_func_t);
    uint32_t ops[2] = { 0, func_type };
    f->def = spv_new_inst(m, SPV_OP_FUNCTION, ret_type, id, ops, 2);
    f->prev = m->last_func;
    if (m->last_func) {
        m->last_func->next = f;
    } else {
        m->first_func = f;
    }
    m->last_func = f;
    return f;
}

uint32_t spv_func_param(spv_module_t* m, spv_func_t* f, uint32_t type) {
    uint32_t id = spv_new_id(m);
    spv_list_append(&f->params, spv_new_inst(m, SPV_OP_FUNCTION_PARAMETER, type, id, 0, 0));
    return id;
}

spv_block_t* spv_block_new(spv_module_t* m, spv_func_t* f, uint32_t label) {
    spv_block_t* b = ARENA_NEW(m->arena, spv_block_t);
    b->label = label;
    b->prev = f->last;
    if (f->last) {
        f->last->next = b;
    } else {
        f->first = b;
    }
    f->last = b;
    return b;
}

spv_inst_t* spv_emit(spv_module_t* m, spv_block_t* b, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops) {
    SKCC_ASSERT(!spv_block_terminator(b));
    spv_inst_t* inst = spv_new_inst(m, op, type, id, ops, num_ops);
    spv_list_append(&b->insts, inst);
    return inst;
}

bool spv_is_terminator(uint16_t op) {
    switch (op) {
        case SPV_OP_BRANCH:
        case SPV_OP_BRANCH_CONDITIONAL:
        case SPV_OP_SWITCH:
        case SPV_OP_KILL:
        case SPV_OP_RETURN:
        case SPV_OP_RETURN_VALUE:
        case SPV_OP_UNREACHABLE:
            return true;
        default:
            return false;
    }
}

spv_inst_t* spv_block_terminator(const spv_block_t* b) {
    return (b->insts.last && spv_is_terminator(b->insts.last->op)) ? b->insts.last : 0;
}

// --- operands ---

int spv_id_operands(const spv_inst_t* inst, int* idx) {
    const op_info_t* info = op_info(inst->op);
    int n = 0;
    int k = 0;
    for (const char* p = info ? info->pat : ""; *p && (k < inst->num_ops); p++) {
        switch (*p) {
            case 'i':
                idx[n++] = k++;
                break;
            case 'I':
                while (k < inst->num_ops) {
                    idx[n++] = k++;
                }
                break;
            case 'o':
                // image operand mask, then ids
                for (k++; k < inst->num_ops; k++) {
                    idx[n++] = k;
                }
                break;
            case 'w':
                // switch: (literal, label) pairs
                for (k++; k < inst->num_ops; k += 2) {
                    idx[n++] = k;
                }
                break;
            case 's':
                // string: the last word has a zero byte
                while (k < inst->num_ops) {
                    uint32_t w = inst->ops[k++];
                    if (!(w & 0xFFu) || !(w & 0xFF00u) || !(w & 0xFF0000u) || !(w & 0xFF000000u)) {
                        break;
                    }
                }
                break;
            case 'N':
            case 'e':
            case 'd':
            case 'L':
                k = inst->num_ops;
                break;
            default:
                k++;
                break;
        }
    }
    return n;
}

// --- image formats ---

static const struct {
    const char* name;
    bool extended;
} image_formats[] = {
    { "rgba32f", false }, { "rgba16f", false }, { "r32f", false }, { "rgba8", false }, { "rgba8_snorm", false },
    { "rg32f", true }, { "rg16f", true }, { "r11f_g11f_b10f", true }, { "r16f", true }, { "rgba16", true },
    { "rgb10_a2", true }, { "rg16", true }, { "rg8", true }, { "r16", true }, { "r8", true },
    { "rgba16_snorm", true }, { "rg16_snorm", true }, { "rg8_snorm", true }, { "r16_snorm", true }, { "r8_snorm", true },
    { "rgba32i", false }, { "rgba16i", false }, { "rgba8i", false }, { "r32i", false }, { "rg32i", true },
    { "rg16i", true }, { "rg8i", true }, { "r16i", true }, { "r8i", true }, { "rgba32ui", false },
    { "rgba16ui", false }, { "rgba8ui", false }, { "r32ui", false }, { "rgb10_a2ui", true }, { "rg32ui", true },
    { "rg16ui", true }, { "rg8ui", true }, { "r16ui", true }, { "r8ui", true },
};

const char* spv_image_format_name(uint32_t format) {
    return ((format >= 1) && (format <= SKCC_COUNTOF(image_formats))) ? image_formats[format - 1].name : 0;
}

uint32_t spv_image_format_from_name(str_t name) {
    for (int i = 0; i < SKCC_COUNTOF(image_formats); i++) {
        const char* n = image_formats[i].name;
        int len = (int)strlen(n);
        bool eq = (len == name.len);
        for (int k = 0; eq && (k < len); k++) {
            char c = name.ptr[k];
            eq = ((((c >= 'A') && (c <= 'Z')) ? (char)(c + 32) : c) == n[k]);
        }
        if (eq) {
            return (uint32_t)(i + 1);
        }
    }
    return 0;
}

bool spv_image_format_extended(uint32_t format) {
    return ((format >= 1) && (format <= SKCC_COUNTOF(image_formats))) && image_formats[format - 1].extended;
}

// --- binary writer ---

static void write_inst(arena_t* a, spv_words_t* out, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops) {
    uint32_t wc = 1 + (type ? 1u : 0u) + (id ? 1u : 0u) + (uint32_t)num_ops;
    arr_push(a, out, (wc << 16) | op);
    if (type) {
        arr_push(a, out, type);
    }
    if (id) {
        arr_push(a, out, id);
    }
    for (int i = 0; i < num_ops; i++) {
        arr_push(a, out, ops[i]);
    }
}

static void write_list(arena_t* a, spv_words_t* out, const spv_list_t* l) {
    for (const spv_inst_t* i = l->first; i; i = i->next) {
        write_inst(a, out, i->op, i->type, i->id, i->ops, i->num_ops);
    }
}

void spv_write(const spv_module_t* m, arena_t* a, spv_words_t* out) {
    uint32_t header[5] = { SPV_MAGIC, m->version, m->generator, m->bound, 0 };
    for (int i = 0; i < 5; i++) {
        arr_push(a, out, header[i]);
    }
    for (int s = 0; s < SPV_SEC_NUM; s++) {
        write_list(a, out, &m->sections[s]);
    }
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        const spv_inst_t* d = f->def;
        write_inst(a, out, d->op, d->type, d->id, d->ops, d->num_ops);
        write_list(a, out, &f->params);
        for (const spv_block_t* b = f->first; b; b = b->next) {
            write_inst(a, out, SPV_OP_LABEL, 0, b->label, 0, 0);
            write_list(a, out, &b->insts);
        }
        write_inst(a, out, SPV_OP_FUNCTION_END, 0, 0, 0, 0);
    }
}

// --- binary reader ---

static spv_section_t section_of(uint16_t op) {
    switch (op) {
        case SPV_OP_CAPABILITY: return SPV_SEC_CAPABILITY;
        case SPV_OP_EXT_INST_IMPORT: return SPV_SEC_EXT_INST_IMPORT;
        case SPV_OP_MEMORY_MODEL: return SPV_SEC_MEMORY_MODEL;
        case SPV_OP_ENTRY_POINT: return SPV_SEC_ENTRY_POINT;
        case SPV_OP_EXECUTION_MODE: return SPV_SEC_EXECUTION_MODE;
        case SPV_OP_SOURCE:
        case SPV_OP_NAME:
        case SPV_OP_MEMBER_NAME: return SPV_SEC_DEBUG;
        case SPV_OP_DECORATE:
        case SPV_OP_MEMBER_DECORATE: return SPV_SEC_ANNOTATION;
        default: return SPV_SEC_GLOBALS;
    }
}

bool spv_read(spv_module_t* m, arena_t* a, const uint32_t* words, int num_words, strbuf_t* err) {
    spv_init(m, a);
    if ((num_words < 5) || (words[0] != SPV_MAGIC)) {
        sb_puts(err, "not a SPIR-V binary");
        return false;
    }
    m->version = words[1];
    m->generator = words[2];
    uint32_t bound = words[3];
    // each result id needs an instruction of at least 2 words
    if ((bound == 0) || (bound > (uint32_t)num_words)) {
        sb_printf(err, "bad id bound %u", bound);
        return false;
    }
    while (m->bound < bound) {
        spv_new_id(m);
    }
    spv_func_t* func = 0;
    spv_block_t* block = 0;
    int pos = 5;
    while (pos < num_words) {
        uint32_t wc = words[pos] >> 16;
        uint16_t op = (uint16_t)(words[pos] & 0xFFFF);
        int res = spv_op_result_kind(op);
        if ((wc == 0) || (pos + (int)wc > num_words)) {
            sb_printf(err, "bad word count at word %d", pos);
            return false;
        }
        if (res < 0) {
            sb_printf(err, "unsupported opcode %d at word %d", op, pos);
            return false;
        }
        if ((int)wc - 1 < res) {
            sb_printf(err, "bad instruction %s at word %d", spv_op_name(op), pos);
            return false;
        }
        const uint32_t* w = words + pos + 1;
        int n = (int)wc - 1;
        uint32_t type = 0;
        uint32_t id = 0;
        if (res == 2) {
            type = w[0];
            id = w[1];
            w += 2;
            n -= 2;
        } else if (res == 1) {
            id = w[0];
            w += 1;
            n -= 1;
        }
        if ((id >= bound) || ((res > 0) && (id == 0))) {
            sb_printf(err, "bad instruction %s at word %d", spv_op_name(op), pos);
            return false;
        }
        pos += (int)wc;
        if (op == SPV_OP_FUNCTION) {
            func = spv_func_new(m, type, n > 1 ? w[1] : 0, id);
            func->def->ops[0] = (n > 0) ? w[0] : 0;
            block = 0;
        } else if (op == SPV_OP_FUNCTION_END) {
            func = 0;
            block = 0;
        } else if (func && (op == SPV_OP_FUNCTION_PARAMETER)) {
            spv_list_append(&func->params, spv_new_inst(m, op, type, id, 0, 0));
        } else if (func && (op == SPV_OP_LABEL)) {
            block = spv_block_new(m, func, id);
        } else if (func) {
            if (!block) {
                sb_printf(err, "instruction %s outside of a block", spv_op_name(op));
                return false;
            }
            spv_list_append(&block->insts, spv_new_inst(m, op, type, id, w, n));
        } else {
            spv_inst_t* inst = spv_add(m, section_of(op), op, type, id, w, n);
            if ((op == SPV_OP_EXT_INST_IMPORT) && (n >= 3) && (memcmp(w, "GLSL.std.450", 12) == 0)) {
                m->glsl_ext = inst->id;
            }
        }
    }
    return true;
}

// --- text dump ---

typedef struct {
    uint32_t value;
    const char* name;
} enum_name_t;

static const enum_name_t cap_names[] = {
    { 0, "Matrix" }, { 1, "Shader" }, { 2, "Geometry" }, { 10, "Float64" }, { 25, "ImageGatherExtended" },
    { 27, "StorageImageMultisample" }, { 32, "ClipDistance" }, { 33, "CullDistance" }, { 34, "ImageCubeArray" },
    { 35, "SampleRateShading" }, { 36, "ImageRect" }, { 37, "SampledRect" }, { 40, "InputAttachment" },
    { 43, "Sampled1D" }, { 44, "Image1D" }, { 45, "SampledCubeArray" }, { 46, "SampledBuffer" },
    { 47, "ImageBuffer" }, { 48, "ImageMSArray" }, { 49, "StorageImageExtendedFormats" }, { 50, "ImageQuery" },
    { 51, "DerivativeControl" }, { 52, "InterpolationFunction" }, { 55, "StorageImageReadWithoutFormat" },
    { 56, "StorageImageWriteWithoutFormat" }, { 57, "MultiViewport" }, { 0xFFFFFFFF, 0 },
};

static const enum_name_t model_names[] = {
    { 0, "Vertex" }, { 4, "Fragment" }, { 5, "GLCompute" }, { 0xFFFFFFFF, 0 },
};

static const enum_name_t mode_names[] = {
    { 7, "OriginUpperLeft" }, { 9, "EarlyFragmentTests" }, { 12, "DepthReplacing" }, { 14, "DepthGreater" },
    { 15, "DepthLess" }, { 16, "DepthUnchanged" }, { 17, "LocalSize" }, { 0xFFFFFFFF, 0 },
};

static const enum_name_t sc_names[] = {
    { 0, "UniformConstant" }, { 1, "Input" }, { 2, "Uniform" }, { 3, "Output" }, { 4, "Workgroup" },
    { 6, "Private" }, { 7, "Function" }, { 9, "PushConstant" }, { 11, "Image" }, { 0xFFFFFFFF, 0 },
};

static const enum_name_t dim_names[] = {
    { 0, "1D" }, { 1, "2D" }, { 2, "3D" }, { 3, "Cube" }, { 4, "Rect" }, { 5, "Buffer" }, { 6, "SubpassData" },
    { 0xFFFFFFFF, 0 },
};

static const enum_name_t deco_names[] = {
    { 1, "SpecId" }, { 2, "Block" }, { 3, "BufferBlock" }, { 4, "RowMajor" }, { 5, "ColMajor" },
    { 6, "ArrayStride" }, { 7, "MatrixStride" }, { 11, "BuiltIn" }, { 13, "NoPerspective" }, { 14, "Flat" },
    { 16, "Centroid" }, { 17, "Sample" }, { 18, "Invariant" }, { 19, "Restrict" }, { 21, "Volatile" },
    { 23, "Coherent" }, { 24, "NonWritable" }, { 25, "NonReadable" }, { 30, "Location" }, { 31, "Component" }, { 32, "Index" },
    { 33, "Binding" }, { 34, "DescriptorSet" }, { 35, "Offset" }, { 43, "InputAttachmentIndex" },
    { 0xFFFFFFFF, 0 },
};

static const enum_name_t builtin_names[] = {
    { 0, "Position" }, { 1, "PointSize" }, { 3, "ClipDistance" }, { 4, "CullDistance" }, { 7, "PrimitiveId" },
    { 9, "Layer" }, { 10, "ViewportIndex" }, { 15, "FragCoord" }, { 16, "PointCoord" }, { 17, "FrontFacing" },
    { 18, "SampleId" }, { 19, "SamplePosition" }, { 20, "SampleMask" }, { 22, "FragDepth" },
    { 23, "HelperInvocation" }, { 24, "NumWorkgroups" }, { 25, "WorkgroupSize" }, { 26, "WorkgroupId" },
    { 27, "LocalInvocationId" }, { 28, "GlobalInvocationId" }, { 29, "LocalInvocationIndex" },
    { 42, "VertexIndex" }, { 43, "InstanceIndex" }, { 0xFFFFFFFF, 0 },
};

static const enum_name_t glsl_names[] = {
#define SPV_GLSL_NAME(e, name, value) { value, #name },
    SPV_GLSL_INSTS(SPV_GLSL_NAME)
#undef SPV_GLSL_NAME
    { 0xFFFFFFFF, 0 },
};

static void put_enum(strbuf_t* sb, const enum_name_t* names, uint32_t v) {
    for (int i = 0; names[i].name; i++) {
        if (names[i].value == v) {
            sb_printf(sb, " %s", names[i].name);
            return;
        }
    }
    sb_printf(sb, " %u", v);
}

static void put_const(const spv_module_t* m, strbuf_t* sb, const spv_inst_t* inst, int* k) {
    const spv_inst_t* t = spv_def(m, inst->type);
    if (t && (t->op == SPV_OP_TYPE_FLOAT) && (t->ops[0] == 64) && (*k + 1 < inst->num_ops)) {
        uint64_t bits = (uint64_t)inst->ops[*k] | ((uint64_t)inst->ops[*k + 1] << 32);
        double d;
        memcpy(&d, &bits, 8);
        sb_printf(sb, " %.17g", d);
        *k += 2;
    } else if (t && (t->op == SPV_OP_TYPE_FLOAT)) {
        float f;
        memcpy(&f, &inst->ops[*k], 4);
        sb_printf(sb, " %.9g", (double)f);
        *k += 1;
    } else if (t && (t->op == SPV_OP_TYPE_INT) && (t->ops[1] == 1)) {
        sb_printf(sb, " %d", (int32_t)inst->ops[*k]);
        *k += 1;
    } else {
        sb_printf(sb, " %u", inst->ops[*k]);
        *k += 1;
    }
}

static void put_image_ops(strbuf_t* sb, const spv_inst_t* inst, int* k) {
    if (*k >= inst->num_ops) {
        return;
    }
    static const char* bits[] = { "Bias", "Lod", "Grad", "ConstOffset", "Offset", "ConstOffsets", "Sample", "MinLod" };
    uint32_t mask = inst->ops[(*k)++];
    sb_putc(sb, ' ');
    bool first = true;
    for (int b = 0; b < 8; b++) {
        if (mask & (1u << b)) {
            sb_printf(sb, "%s%s", first ? "" : "|", bits[b]);
            first = false;
        }
    }
    for (; *k < inst->num_ops; (*k)++) {
        sb_printf(sb, " %%%u", inst->ops[*k]);
    }
}

static void dump_inst(const spv_module_t* m, strbuf_t* sb, uint16_t op, const spv_inst_t* inst) {
    const op_info_t* info = op_info(op);
    if (inst && inst->id) {
        sb_printf(sb, "%%%u = ", inst->id);
    }
    sb_puts(sb, info ? info->name : "Op?");
    if (!inst) {
        sb_putc(sb, '\n');
        return;
    }
    if (inst->type) {
        sb_printf(sb, " %%%u", inst->type);
    }
    const char* pat = info ? info->pat : "";
    int k = 0;
    for (const char* p = pat; *p && (k < inst->num_ops); p++) {
        uint32_t v = inst->ops[k];
        switch (*p) {
            case 'i':
                sb_printf(sb, " %%%u", v);
                k++;
                break;
            case 'I':
                for (; k < inst->num_ops; k++) {
                    sb_printf(sb, " %%%u", inst->ops[k]);
                }
                break;
            case 'n':
                sb_printf(sb, " %u", v);
                k++;
                break;
            case 'N':
                for (; k < inst->num_ops; k++) {
                    sb_printf(sb, " %u", inst->ops[k]);
                }
                break;
            case 's': {
                sb_puts(sb, " \"");
                for (; k < inst->num_ops; k++) {
                    uint32_t word = inst->ops[k];
                    bool end = false;
                    for (int b = 0; b < 4; b++) {
                        char ch = (char)((word >> (8 * b)) & 0xFF);
                        if (ch == 0) {
                            end = true;
                            break;
                        }
                        sb_putc(sb, ch);
                    }
                    if (end) {
                        k++;
                        break;
                    }
                }
                sb_putc(sb, '"');
                break;
            }
            case 'c':
                put_enum(sb, cap_names, v);
                k++;
                break;
            case 'x':
                put_enum(sb, model_names, v);
                k++;
                break;
            case 'e':
                put_enum(sb, mode_names, v);
                for (k++; k < inst->num_ops; k++) {
                    sb_printf(sb, " %u", inst->ops[k]);
                }
                break;
            case 'S':
                put_enum(sb, sc_names, v);
                k++;
                break;
            case 'D':
                put_enum(sb, dim_names, v);
                k++;
                break;
            case 'F':
                sb_printf(sb, " %u", v);
                k++;
                break;
            case 'd':
                put_enum(sb, deco_names, v);
                k++;
                if ((v == SPV_DECO_BUILT_IN) && (k < inst->num_ops)) {
                    put_enum(sb, builtin_names, inst->ops[k++]);
                }
                for (; k < inst->num_ops; k++) {
                    sb_printf(sb, " %u", inst->ops[k]);
                }
                break;
            case 'o':
                put_image_ops(sb, inst, &k);
                break;
            case 'L':
                while (k < inst->num_ops) {
                    put_const(m, sb, inst, &k);
                }
                break;
            case 'g':
                if ((k > 0) && (inst->ops[k - 1] == m->glsl_ext)) {
                    put_enum(sb, glsl_names, v);
                } else {
                    sb_printf(sb, " %u", v);
                }
                k++;
                break;
            case 'w':
                for (; k + 1 < inst->num_ops; k += 2) {
                    sb_printf(sb, " %d %%%u", (int32_t)inst->ops[k], inst->ops[k + 1]);
                }
                break;
            case 'm':
                sb_puts(sb, (v == 0) ? " Logical" : " ?");
                k++;
                if (k < inst->num_ops) {
                    sb_puts(sb, (inst->ops[k] == 1) ? " GLSL450" : " ?");
                    k++;
                }
                break;
            default:
                SKCC_ASSERT_UNREACHABLE();
                break;
        }
    }
    for (; k < inst->num_ops; k++) {
        sb_printf(sb, " %u", inst->ops[k]);
    }
    sb_putc(sb, '\n');
}

void spv_dump(const spv_module_t* m, strbuf_t* sb) {
    for (int s = 0; s < SPV_SEC_NUM; s++) {
        for (const spv_inst_t* i = m->sections[s].first; i; i = i->next) {
            dump_inst(m, sb, i->op, i);
        }
    }
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        dump_inst(m, sb, f->def->op, f->def);
        for (const spv_inst_t* i = f->params.first; i; i = i->next) {
            dump_inst(m, sb, i->op, i);
        }
        for (const spv_block_t* b = f->first; b; b = b->next) {
            sb_printf(sb, "%%%u = OpLabel\n", b->label);
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                sb_puts(sb, "  ");
                dump_inst(m, sb, i->op, i);
            }
        }
        dump_inst(m, sb, SPV_OP_FUNCTION_END, 0);
    }
}
