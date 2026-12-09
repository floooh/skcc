// LLM maintained
// SPIR-V module tests: ids, lists, unique types and constants,
// module-level instructions, binary round trip, text dump.
#include "test.h"

static _skcc_spv_module_t spv_mod;

static void spv_init(void) {
    _skcc_spv_init(&spv_mod, t_arena());
}

static int count_ops(_skcc_spv_section_t sec, uint16_t op) {
    int n = 0;
    for (const _skcc_spv_inst_t* i = spv_mod.sections[sec].first; i; i = i->next) {
        n += (i->op == op) ? 1 : 0;
    }
    return n;
}

// a minimal fragment shader: one output, stores a constant
static void build_frag(_skcc_spv_module_t* m) {
    _skcc_spv_capability(m, _SKCC_SPV_CAP_SHADER);
    _skcc_spv_glsl_ext(m);
    _skcc_spv_add(m, _SKCC_SPV_SEC_MEMORY_MODEL, _SKCC_SPV_OP_MEMORY_MODEL, 0, 0, (uint32_t[]){ 0, 1 }, 2);
    uint32_t f32 = _skcc_spv_type_float(m, 32);
    uint32_t v4 = _skcc_spv_type_vector(m, f32, 4);
    uint32_t out = _skcc_spv_global_var(m, _skcc_spv_type_pointer(m, _SKCC_SPV_SC_OUTPUT, v4), _SKCC_SPV_SC_OUTPUT, 0);
    _skcc_spv_name(m, out, _SKCC_STR("color"));
    _skcc_spv_decorate1(m, out, _SKCC_SPV_DECO_LOCATION, 0);
    uint32_t one = _skcc_spv_const_float(m, 1.0f);
    uint32_t vone = _skcc_spv_constant(m, _SKCC_SPV_OP_CONSTANT_COMPOSITE, v4, (uint32_t[]){ one, one, one, one }, 4);
    uint32_t vd = _skcc_spv_type_void(m);
    uint32_t fty = _skcc_spv_type(m, _SKCC_SPV_OP_TYPE_FUNCTION, (uint32_t[]){ vd }, 1);
    uint32_t main_id = _skcc_spv_new_id(m);
    _skcc_spv_func_t* f = _skcc_spv_func_new(m, vd, fty, main_id);
    _skcc_spv_words_t ep = { 0 };
    _skcc_arr_push(m->arena, &ep, (uint32_t)_SKCC_SPV_MODEL_FRAGMENT);
    _skcc_arr_push(m->arena, &ep, main_id);
    _skcc_spv_put_str(m->arena, &ep, _SKCC_STR("main"));
    _skcc_arr_push(m->arena, &ep, out);
    _skcc_spv_add(m, _SKCC_SPV_SEC_ENTRY_POINT, _SKCC_SPV_OP_ENTRY_POINT, 0, 0, ep.items, ep.len);
    _skcc_spv_add(m, _SKCC_SPV_SEC_EXECUTION_MODE, _SKCC_SPV_OP_EXECUTION_MODE, 0, 0, (uint32_t[]){ main_id, _SKCC_SPV_MODE_ORIGIN_UPPER_LEFT }, 2);
    _skcc_spv_block_t* b = _skcc_spv_block_new(m, f, _skcc_spv_new_id(m));
    _skcc_spv_emit(m, b, _SKCC_SPV_OP_STORE, 0, 0, (uint32_t[]){ out, vone }, 2);
    _skcc_spv_emit(m, b, _SKCC_SPV_OP_RETURN, 0, 0, 0, 0);
}

TEST(spv_ids) {
    spv_init();
    T_EQ_INT(spv_mod.bound, 1);
    T_EQ_INT(_skcc_spv_new_id(&spv_mod), 1);
    T_EQ_INT(_skcc_spv_new_id(&spv_mod), 2);
    T_EQ_INT(spv_mod.bound, 3);
    T_ASSERT(_skcc_spv_def(&spv_mod, 1) == 0);
    uint32_t t = _skcc_spv_type_float(&spv_mod, 32);
    T_EQ_INT(t, 3);
    T_ASSERT(_skcc_spv_def(&spv_mod, t) && (_skcc_spv_def(&spv_mod, t)->op == _SKCC_SPV_OP_TYPE_FLOAT));
    T_ASSERT(_skcc_spv_def(&spv_mod, 1000) == 0);
}

TEST(spv_op_table) {
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_spv_op_name(_SKCC_SPV_OP_TYPE_FLOAT)), "OpTypeFloat");
    T_EQ_CSTR(_skcc_str_from_cstr(_skcc_spv_op_name(_SKCC_SPV_OP_STORE)), "OpStore");
    T_EQ_INT(_skcc_spv_op_result_kind(_SKCC_SPV_OP_TYPE_FLOAT), 1);
    T_EQ_INT(_skcc_spv_op_result_kind(_SKCC_SPV_OP_CONSTANT), 2);
    T_EQ_INT(_skcc_spv_op_result_kind(_SKCC_SPV_OP_STORE), 0);
    T_EQ_INT(_skcc_spv_op_result_kind(0xFFFF), -1);
    T_ASSERT(_skcc_spv_is_terminator(_SKCC_SPV_OP_RETURN));
    T_ASSERT(_skcc_spv_is_terminator(_SKCC_SPV_OP_BRANCH));
    T_ASSERT(_skcc_spv_is_terminator(_SKCC_SPV_OP_KILL));
    T_ASSERT(!_skcc_spv_is_terminator(_SKCC_SPV_OP_STORE));
}

TEST(spv_lists) {
    spv_init();
    _skcc_spv_list_t l = { 0 };
    _skcc_spv_inst_t* a = _skcc_spv_new_inst(&spv_mod, _SKCC_SPV_OP_NOP, 0, 0, 0, 0);
    _skcc_spv_inst_t* b = _skcc_spv_new_inst(&spv_mod, _SKCC_SPV_OP_NOP, 0, 0, 0, 0);
    _skcc_spv_inst_t* c = _skcc_spv_new_inst(&spv_mod, _SKCC_SPV_OP_NOP, 0, 0, 0, 0);
    _skcc_spv_list_append(&l, b);
    _skcc_spv_list_prepend(&l, a);
    _skcc_spv_list_append(&l, c);
    T_ASSERT((l.first == a) && (a->next == b) && (b->next == c) && (l.last == c));
    T_ASSERT((c->prev == b) && (b->prev == a) && (a->prev == 0));
    _skcc_spv_list_remove(&l, b);
    T_ASSERT((a->next == c) && (c->prev == a));
    _skcc_spv_list_insert_before(&l, a, b);
    T_ASSERT((l.first == b) && (b->next == a) && (a->prev == b));
    _skcc_spv_list_remove(&l, c);
    T_ASSERT((l.last == a) && (a->next == 0));
    _skcc_spv_list_remove(&l, b);
    _skcc_spv_list_remove(&l, a);
    T_ASSERT((l.first == 0) && (l.last == 0));
}

TEST(spv_unique_types) {
    spv_init();
    uint32_t f32 = _skcc_spv_type_float(&spv_mod, 32);
    T_EQ_INT(_skcc_spv_type_float(&spv_mod, 32), f32);
    T_ASSERT(_skcc_spv_type_float(&spv_mod, 64) != f32);
    uint32_t i32 = _skcc_spv_type_int(&spv_mod, true);
    uint32_t u32 = _skcc_spv_type_int(&spv_mod, false);
    T_ASSERT((i32 != u32) && (i32 != f32));
    uint32_t v3 = _skcc_spv_type_vector(&spv_mod, f32, 3);
    T_EQ_INT(_skcc_spv_type_vector(&spv_mod, f32, 3), v3);
    T_ASSERT(_skcc_spv_type_vector(&spv_mod, f32, 4) != v3);
    T_ASSERT(_skcc_spv_type_vector(&spv_mod, i32, 3) != v3);
    uint32_t p = _skcc_spv_type_pointer(&spv_mod, _SKCC_SPV_SC_FUNCTION, v3);
    T_EQ_INT(_skcc_spv_type_pointer(&spv_mod, _SKCC_SPV_SC_FUNCTION, v3), p);
    T_ASSERT(_skcc_spv_type_pointer(&spv_mod, _SKCC_SPV_SC_OUTPUT, v3) != p);
    T_EQ_INT(_skcc_spv_type_void(&spv_mod), _skcc_spv_type_void(&spv_mod));
    T_EQ_INT(_skcc_spv_type_bool(&spv_mod), _skcc_spv_type_bool(&spv_mod));
    // distinct types are never shared
    uint32_t s1 = _skcc_spv_type_distinct(&spv_mod, _SKCC_SPV_OP_TYPE_STRUCT, &f32, 1);
    uint32_t s2 = _skcc_spv_type_distinct(&spv_mod, _SKCC_SPV_OP_TYPE_STRUCT, &f32, 1);
    T_ASSERT(s1 != s2);
    uint32_t s3 = _skcc_spv_type(&spv_mod, _SKCC_SPV_OP_TYPE_STRUCT, &f32, 1);
    T_ASSERT((s3 != s1) && (s3 != s2));
    T_EQ_INT(_skcc_spv_type(&spv_mod, _SKCC_SPV_OP_TYPE_STRUCT, &f32, 1), s3);
    T_EQ_INT(count_ops(_SKCC_SPV_SEC_GLOBALS, _SKCC_SPV_OP_TYPE_FLOAT), 2);
    T_EQ_INT(count_ops(_SKCC_SPV_SEC_GLOBALS, _SKCC_SPV_OP_TYPE_STRUCT), 3);
}

TEST(spv_unique_constants) {
    spv_init();
    uint32_t i3 = _skcc_spv_const_int(&spv_mod, 3);
    T_EQ_INT(_skcc_spv_const_int(&spv_mod, 3), i3);
    T_ASSERT(_skcc_spv_const_int(&spv_mod, 4) != i3);
    T_ASSERT(_skcc_spv_const_uint(&spv_mod, 3) != i3);
    uint32_t f = _skcc_spv_const_float(&spv_mod, 0.5f);
    T_EQ_INT(_skcc_spv_const_float(&spv_mod, 0.5f), f);
    T_ASSERT(_skcc_spv_const_float(&spv_mod, 1.0f) != f);
    uint32_t t = _skcc_spv_const_bool(&spv_mod, true);
    uint32_t fl = _skcc_spv_const_bool(&spv_mod, false);
    T_ASSERT(t != fl);
    T_EQ_INT(_skcc_spv_def(&spv_mod, t)->op, _SKCC_SPV_OP_CONSTANT_TRUE);
    T_EQ_INT(_skcc_spv_def(&spv_mod, fl)->op, _SKCC_SPV_OP_CONSTANT_FALSE);
    T_EQ_INT(_skcc_spv_const_bool(&spv_mod, true), t);
    _skcc_spv_inst_t* c = _skcc_spv_def(&spv_mod, i3);
    T_EQ_INT(c->op, _SKCC_SPV_OP_CONSTANT);
    T_EQ_INT(c->type, _skcc_spv_type_int(&spv_mod, true));
    T_EQ_INT(c->ops[0], 3);
}

// unique lookup after removed globals (opt/dce) and with duplicates:
// always the first matching global in section order, as a linear search
TEST(spv_unique_removed) {
    spv_init();
    _skcc_spv_module_t* m = &spv_mod;
    _skcc_spv_list_t* g = &m->sections[_SKCC_SPV_SEC_GLOBALS];
    uint32_t i32 = _skcc_spv_type_int(m, true);
    uint32_t c1 = _skcc_spv_const_int(m, 1);
    uint32_t c2 = _skcc_spv_const_int(m, 2);
    // a duplicate that the builder did not make (spv_read, spec constants): the first one wins
    uint32_t dup = _skcc_spv_new_id(m);
    _skcc_spv_add(m, _SKCC_SPV_SEC_GLOBALS, _SKCC_SPV_OP_CONSTANT, i32, dup, (uint32_t[]){ 2 }, 1);
    T_EQ_INT(_skcc_spv_const_int(m, 2), c2);
    // remove the first one as opt/dce does: the duplicate is found
    _skcc_spv_list_remove(g, _skcc_spv_def(m, c2));
    m->defs.items[c2] = 0;
    T_EQ_INT(_skcc_spv_const_int(m, 2), dup);
    // remove the last instruction of the map, then add new ones
    _skcc_spv_list_remove(g, _skcc_spv_def(m, dup));
    m->defs.items[dup] = 0;
    uint32_t c3 = _skcc_spv_const_int(m, 3);
    uint32_t c2b = _skcc_spv_const_int(m, 2);
    T_ASSERT((c2b != c2) && (c2b != dup) && (c2b > c3));
    T_EQ_INT(_skcc_spv_const_int(m, 1), c1);
    T_EQ_INT(_skcc_spv_const_int(m, 3), c3);
    T_EQ_INT(_skcc_spv_const_int(m, 2), c2b);
    // a removed instruction that keeps its id table entry is not returned
    _skcc_spv_list_remove(g, _skcc_spv_def(m, c3));
    uint32_t c3b = _skcc_spv_const_int(m, 3);
    T_ASSERT(c3b != c3);
    // the map gives the same ids as the linear search
    for (int v = 0; v < 200; v++) {
        uint32_t id = _skcc_spv_const_int(m, v % 50);
        T_EQ_INT(id, _skcc_spv_find_global_slow(m, _SKCC_SPV_OP_CONSTANT, i32, (uint32_t[]){ (uint32_t)(v % 50) }, 1));
        if ((v % 7) == 0) {
            _skcc_spv_list_remove(g, _skcc_spv_def(m, id));
            m->defs.items[id] = 0;
        }
    }
    // long keys go through the arena
    uint32_t ops[100];
    for (int i = 0; i < 100; i++) {
        ops[i] = c1;
    }
    uint32_t big = _skcc_spv_type(m, _SKCC_SPV_OP_TYPE_STRUCT, ops, 100);
    T_EQ_INT(_skcc_spv_type(m, _SKCC_SPV_OP_TYPE_STRUCT, ops, 100), big);
    T_ASSERT(_skcc_spv_type(m, _SKCC_SPV_OP_TYPE_STRUCT, ops, 99) != big);
}

TEST(spv_module_insts) {
    spv_init();
    _skcc_spv_capability(&spv_mod, _SKCC_SPV_CAP_SHADER);
    _skcc_spv_capability(&spv_mod, _SKCC_SPV_CAP_SHADER);
    T_EQ_INT(count_ops(_SKCC_SPV_SEC_CAPABILITY, _SKCC_SPV_OP_CAPABILITY), 1);
    uint32_t g = _skcc_spv_glsl_ext(&spv_mod);
    T_EQ_INT(_skcc_spv_glsl_ext(&spv_mod), g);
    T_EQ_INT(spv_mod.glsl_ext, g);
    T_EQ_INT(count_ops(_SKCC_SPV_SEC_EXT_INST_IMPORT, _SKCC_SPV_OP_EXT_INST_IMPORT), 1);
    uint32_t id = _skcc_spv_new_id(&spv_mod);
    _skcc_spv_name(&spv_mod, id, _SKCC_STR(""));
    T_EQ_INT(count_ops(_SKCC_SPV_SEC_DEBUG, _SKCC_SPV_OP_NAME), 0);
    _skcc_spv_name(&spv_mod, id, _SKCC_STR("abcd"));
    T_EQ_INT(count_ops(_SKCC_SPV_SEC_DEBUG, _SKCC_SPV_OP_NAME), 1);
    // "abcd" + terminating zero: 2 words
    T_EQ_INT(spv_mod.sections[_SKCC_SPV_SEC_DEBUG].last->num_ops, 3);
    _skcc_spv_decorate1(&spv_mod, id, _SKCC_SPV_DECO_LOCATION, 2);
    const _skcc_spv_inst_t* d = spv_mod.sections[_SKCC_SPV_SEC_ANNOTATION].last;
    T_EQ_INT(d->op, _SKCC_SPV_OP_DECORATE);
    T_EQ_INT(d->num_ops, 3);
    T_EQ_INT(d->ops[2], 2);
}

TEST(spv_strings) {
    _skcc_spv_words_t w = { 0 };
    _skcc_spv_put_str(t_arena(), &w, _SKCC_STR("abc"));
    T_EQ_INT(w.len, 1);
    T_EQ_INT(w.items[0], 0x00636261);
    w.len = 0;
    _skcc_spv_put_str(t_arena(), &w, _SKCC_STR(""));
    T_EQ_INT(w.len, 1);
    T_EQ_INT(w.items[0], 0);
}

TEST(spv_get_str) {
    // put_str and get_str are inverse, for lengths at and around word ends
    static const char* names[] = { "", "a", "abc", "abcd", "abcde", "GLSL.std.450" };
    for (int n = 0; n < 6; n++) {
        _skcc_spv_words_t w = { 0 };
        _skcc_arr_push(t_arena(), &w, 7u);
        _skcc_spv_put_str(t_arena(), &w, _skcc_str_from_cstr(names[n]));
        _skcc_arr_push(t_arena(), &w, 8u);
        _skcc_str_t s = _skcc_spv_get_str(t_arena(), w.items, w.len, 1);
        T_ASSERT(_skcc_str_eq_cstr(s, names[n]));
    }
    // the characters are in little-endian order in the words, on every host
    static const uint32_t words[] = { 0x64636261u, 0x00000065u };
    _skcc_str_t s = _skcc_spv_get_str(t_arena(), words, 2, 0);
    T_ASSERT(_skcc_str_eq_cstr(s, "abcde"));
    // no 0 byte: the string ends with the operands
    static const uint32_t open_words[] = { 0x64636261u };
    s = _skcc_spv_get_str(t_arena(), open_words, 1, 0);
    T_ASSERT(_skcc_str_eq(s, _SKCC_STR("abcd")));
    // operand index out of range
    T_EQ_INT(_skcc_spv_get_str(t_arena(), words, 2, 2).len, 0);
}

TEST(spv_id_operands_strings) {
    // OpEntryPoint: model, function id, name, interface ids; the ids after
    // the name are found for names of 1 to 5 characters (word boundaries)
    static const char* names[] = { "m", "abc", "main", "abcde" };
    for (int n = 0; n < 4; n++) {
        _skcc_spv_words_t w = { 0 };
        _skcc_arr_push(t_arena(), &w, 4u);    // Fragment
        _skcc_arr_push(t_arena(), &w, 10u);
        _skcc_spv_put_str(t_arena(), &w, _skcc_str_from_cstr(names[n]));
        _skcc_arr_push(t_arena(), &w, 11u);
        _skcc_arr_push(t_arena(), &w, 12u);
        _skcc_spv_inst_t inst = { 0 };
        inst.op = _SKCC_SPV_OP_ENTRY_POINT;
        inst.ops = w.items;
        inst.num_ops = w.len;
        int idx[8];
        int num = _skcc_spv_id_operands(&inst, idx);
        T_EQ_INT(num, 3);
        T_EQ_INT(inst.ops[idx[0]], 10);
        T_EQ_INT(inst.ops[idx[1]], 11);
        T_EQ_INT(inst.ops[idx[2]], 12);
    }
    // OpName: one id, then the string
    _skcc_spv_words_t w = { 0 };
    _skcc_arr_push(t_arena(), &w, 7u);
    _skcc_spv_put_str(t_arena(), &w, _SKCC_STR("name"));
    _skcc_spv_inst_t nm = { 0 };
    nm.op = _SKCC_SPV_OP_NAME;
    nm.ops = w.items;
    nm.num_ops = w.len;
    int idx[8];
    T_EQ_INT(_skcc_spv_id_operands(&nm, idx), 1);
    T_EQ_INT(idx[0], 0);
}

TEST(spv_blocks) {
    spv_init();
    uint32_t vd = _skcc_spv_type_void(&spv_mod);
    uint32_t fty = _skcc_spv_type(&spv_mod, _SKCC_SPV_OP_TYPE_FUNCTION, &vd, 1);
    _skcc_spv_func_t* f = _skcc_spv_func_new(&spv_mod, vd, fty, _skcc_spv_new_id(&spv_mod));
    uint32_t p = _skcc_spv_func_param(&spv_mod, f, _skcc_spv_type_pointer(&spv_mod, _SKCC_SPV_SC_FUNCTION, _skcc_spv_type_float(&spv_mod, 32)));
    T_ASSERT(f->params.first && (f->params.first->id == p));
    _skcc_spv_block_t* b = _skcc_spv_block_new(&spv_mod, f, _skcc_spv_new_id(&spv_mod));
    T_ASSERT((f->first == b) && (f->last == b));
    T_ASSERT(_skcc_spv_block_terminator(b) == 0);
    _skcc_spv_emit(&spv_mod, b, _SKCC_SPV_OP_RETURN, 0, 0, 0, 0);
    T_ASSERT(_skcc_spv_block_terminator(b) && (_skcc_spv_block_terminator(b)->op == _SKCC_SPV_OP_RETURN));
}

TEST(spv_write_header) {
    spv_init();
    build_frag(&spv_mod);
    _skcc_spv_words_t w = { 0 };
    _skcc_spv_write(&spv_mod, t_arena(), &w);
    T_ASSERT(w.len > 5);
    T_EQ_INT(w.items[0], _SKCC_SPV_MAGIC);
    T_EQ_INT(w.items[1], _SKCC_SPV_VERSION_1_0);
    T_EQ_INT(w.items[2], _SKCC_SPV_GENERATOR);
    T_EQ_INT(w.items[3], spv_mod.bound);
    T_EQ_INT(w.items[4], 0);
    // first instruction: OpCapability Shader
    T_EQ_INT(w.items[5], (2u << 16) | _SKCC_SPV_OP_CAPABILITY);
    T_EQ_INT(w.items[6], _SKCC_SPV_CAP_SHADER);
    // word counts add up to the size
    int pos = 5;
    while (pos < w.len) {
        T_ASSERT((w.items[pos] >> 16) > 0);
        pos += (int)(w.items[pos] >> 16);
    }
    T_EQ_INT(pos, w.len);
}

TEST(spv_round_trip) {
    spv_init();
    build_frag(&spv_mod);
    _skcc_spv_words_t w1 = { 0 };
    _skcc_spv_write(&spv_mod, t_arena(), &w1);
    _skcc_spv_module_t m2;
    _skcc_strbuf_t err;
    _skcc_sb_init(&err, t_arena());
    T_ASSERT(_skcc_spv_read(&m2, t_arena(), w1.items, w1.len, &err));
    T_EQ_INT(m2.bound, spv_mod.bound);
    T_EQ_INT(m2.glsl_ext, spv_mod.glsl_ext);
    _skcc_spv_words_t w2 = { 0 };
    _skcc_spv_write(&m2, t_arena(), &w2);
    T_EQ_INT(w2.len, w1.len);
    T_ASSERT(memcmp(w1.items, w2.items, sizeof(uint32_t) * (size_t)w1.len) == 0);
    _skcc_strbuf_t d1;
    _skcc_strbuf_t d2;
    _skcc_sb_init(&d1, t_arena());
    _skcc_sb_init(&d2, t_arena());
    _skcc_spv_dump(&spv_mod, &d1);
    _skcc_spv_dump(&m2, &d2);
    T_EQ_STR(_skcc_sb_str(&d2), _skcc_sb_str(&d1));
}

TEST(spv_read_errors) {
    spv_init();
    build_frag(&spv_mod);
    _skcc_spv_words_t w = { 0 };
    _skcc_spv_write(&spv_mod, t_arena(), &w);
    _skcc_spv_module_t m2;
    _skcc_strbuf_t err;
    _skcc_sb_init(&err, t_arena());
    uint32_t bad_magic[5] = { 0x12345678, _SKCC_SPV_VERSION_1_0, 0, 1, 0 };
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), bad_magic, 5, &err));
    T_EQ_CSTR(_skcc_sb_str(&err), "not a SPIR-V binary");
    _skcc_sb_clear(&err);
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), w.items, 4, &err));
    // last instruction (OpFunctionEnd) with a word count past the end
    _skcc_sb_clear(&err);
    w.items[w.len - 1] = (3u << 16) | _SKCC_SPV_OP_FUNCTION_END;
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), w.items, w.len, &err));
    T_ASSERT(strstr(_skcc_sb_str(&err).ptr, "bad word count") != 0);
    // unknown opcode
    _skcc_sb_clear(&err);
    uint32_t unknown[6] = { _SKCC_SPV_MAGIC, _SKCC_SPV_VERSION_1_0, 0, 1, 0, (1u << 16) | 0x7FFF };
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), unknown, 6, &err));
    T_ASSERT(strstr(_skcc_sb_str(&err).ptr, "unsupported opcode") != 0);
    // OpLoad with a word count too small for its result type and id
    _skcc_sb_clear(&err);
    uint32_t short_load[7] = { _SKCC_SPV_MAGIC, _SKCC_SPV_VERSION_1_0, 0, 5, 0, (2u << 16) | _SKCC_SPV_OP_LOAD, 1 };
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), short_load, 7, &err));
    T_ASSERT(strstr(_skcc_sb_str(&err).ptr, "bad instruction OpLoad") != 0);
    // result id 0
    _skcc_sb_clear(&err);
    uint32_t zero_id[7] = { _SKCC_SPV_MAGIC, _SKCC_SPV_VERSION_1_0, 0, 5, 0, (2u << 16) | _SKCC_SPV_OP_TYPE_VOID, 0 };
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), zero_id, 7, &err));
    // id bound larger than the binary allows
    _skcc_sb_clear(&err);
    uint32_t big_bound[5] = { _SKCC_SPV_MAGIC, _SKCC_SPV_VERSION_1_0, 0, 0xFFFFFFFFu, 0 };
    T_ASSERT(!_skcc_spv_read(&m2, t_arena(), big_bound, 5, &err));
    T_ASSERT(strstr(_skcc_sb_str(&err).ptr, "bad id bound") != 0);
}

TEST(spv_dump_text) {
    spv_init();
    build_frag(&spv_mod);
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_spv_dump(&spv_mod, &sb);
    const char* expected =
        "OpCapability Shader\n"
        "%1 = OpExtInstImport \"GLSL.std.450\"\n"
        "OpMemoryModel Logical GLSL450\n"
        "OpEntryPoint Fragment %10 \"main\" %5\n"
        "OpExecutionMode %10 OriginUpperLeft\n"
        "OpName %5 \"color\"\n"
        "OpDecorate %5 Location 0\n"
        "%2 = OpTypeFloat 32\n"
        "%3 = OpTypeVector %2 4\n"
        "%4 = OpTypePointer Output %3\n"
        "%5 = OpVariable %4 Output\n"
        "%6 = OpConstant %2 1\n"
        "%7 = OpConstantComposite %3 %6 %6 %6 %6\n"
        "%8 = OpTypeVoid\n"
        "%9 = OpTypeFunction %8\n"
        "%10 = OpFunction %8 0 %9\n"
        "%11 = OpLabel\n"
        "  OpStore %5 %7\n"
        "  OpReturn\n"
        "OpFunctionEnd\n";
    T_EQ_CSTR(_skcc_sb_str(&sb), expected);
}

void suite_spirv_spv(void) {
    RUN(spv_ids);
    RUN(spv_op_table);
    RUN(spv_lists);
    RUN(spv_unique_types);
    RUN(spv_unique_constants);
    RUN(spv_unique_removed);
    RUN(spv_module_insts);
    RUN(spv_strings);
    RUN(spv_get_str);
    RUN(spv_id_operands_strings);
    RUN(spv_blocks);
    RUN(spv_write_header);
    RUN(spv_round_trip);
    RUN(spv_read_errors);
    RUN(spv_dump_text);
}
