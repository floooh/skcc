// LLM maintained
// SPIR-V module tests: ids, lists, unique types and constants,
// module-level instructions, binary round trip, text dump.
#include "test.h"
#include "spirv/spv.h"

static spv_module_t mod;

static void init(void) {
    spv_init(&mod, t_arena());
}

static int count_ops(spv_section_t sec, uint16_t op) {
    int n = 0;
    for (const spv_inst_t* i = mod.sections[sec].first; i; i = i->next) {
        n += (i->op == op) ? 1 : 0;
    }
    return n;
}

// a minimal fragment shader: one output, stores a constant
static void build_frag(spv_module_t* m) {
    spv_capability(m, SPV_CAP_SHADER);
    spv_glsl_ext(m);
    spv_add(m, SPV_SEC_MEMORY_MODEL, SPV_OP_MEMORY_MODEL, 0, 0, (uint32_t[]){ 0, 1 }, 2);
    uint32_t f32 = spv_type_float(m, 32);
    uint32_t v4 = spv_type_vector(m, f32, 4);
    uint32_t out = spv_global_var(m, spv_type_pointer(m, SPV_SC_OUTPUT, v4), SPV_SC_OUTPUT, 0);
    spv_name(m, out, STR("color"));
    spv_decorate1(m, out, SPV_DECO_LOCATION, 0);
    uint32_t one = spv_const_float(m, 1.0f);
    uint32_t vone = spv_constant(m, SPV_OP_CONSTANT_COMPOSITE, v4, (uint32_t[]){ one, one, one, one }, 4);
    uint32_t vd = spv_type_void(m);
    uint32_t fty = spv_type(m, SPV_OP_TYPE_FUNCTION, (uint32_t[]){ vd }, 1);
    uint32_t main_id = spv_new_id(m);
    spv_func_t* f = spv_func_new(m, vd, fty, main_id);
    spv_words_t ep = { 0 };
    arr_push(m->arena, &ep, (uint32_t)SPV_MODEL_FRAGMENT);
    arr_push(m->arena, &ep, main_id);
    spv_put_str(m->arena, &ep, STR("main"));
    arr_push(m->arena, &ep, out);
    spv_add(m, SPV_SEC_ENTRY_POINT, SPV_OP_ENTRY_POINT, 0, 0, ep.items, ep.len);
    spv_add(m, SPV_SEC_EXECUTION_MODE, SPV_OP_EXECUTION_MODE, 0, 0, (uint32_t[]){ main_id, SPV_MODE_ORIGIN_UPPER_LEFT }, 2);
    spv_block_t* b = spv_block_new(m, f, spv_new_id(m));
    spv_emit(m, b, SPV_OP_STORE, 0, 0, (uint32_t[]){ out, vone }, 2);
    spv_emit(m, b, SPV_OP_RETURN, 0, 0, 0, 0);
}

TEST(spv_ids) {
    init();
    T_EQ_INT(mod.bound, 1);
    T_EQ_INT(spv_new_id(&mod), 1);
    T_EQ_INT(spv_new_id(&mod), 2);
    T_EQ_INT(mod.bound, 3);
    T_ASSERT(spv_def(&mod, 1) == 0);
    uint32_t t = spv_type_float(&mod, 32);
    T_EQ_INT(t, 3);
    T_ASSERT(spv_def(&mod, t) && (spv_def(&mod, t)->op == SPV_OP_TYPE_FLOAT));
    T_ASSERT(spv_def(&mod, 1000) == 0);
}

TEST(spv_op_table) {
    T_EQ_CSTR(str_from_cstr(spv_op_name(SPV_OP_TYPE_FLOAT)), "OpTypeFloat");
    T_EQ_CSTR(str_from_cstr(spv_op_name(SPV_OP_STORE)), "OpStore");
    T_EQ_INT(spv_op_result_kind(SPV_OP_TYPE_FLOAT), 1);
    T_EQ_INT(spv_op_result_kind(SPV_OP_CONSTANT), 2);
    T_EQ_INT(spv_op_result_kind(SPV_OP_STORE), 0);
    T_EQ_INT(spv_op_result_kind(0xFFFF), -1);
    T_ASSERT(spv_is_terminator(SPV_OP_RETURN));
    T_ASSERT(spv_is_terminator(SPV_OP_BRANCH));
    T_ASSERT(spv_is_terminator(SPV_OP_KILL));
    T_ASSERT(!spv_is_terminator(SPV_OP_STORE));
}

TEST(spv_lists) {
    init();
    spv_list_t l = { 0 };
    spv_inst_t* a = spv_new_inst(&mod, SPV_OP_NOP, 0, 0, 0, 0);
    spv_inst_t* b = spv_new_inst(&mod, SPV_OP_NOP, 0, 0, 0, 0);
    spv_inst_t* c = spv_new_inst(&mod, SPV_OP_NOP, 0, 0, 0, 0);
    spv_list_append(&l, b);
    spv_list_prepend(&l, a);
    spv_list_append(&l, c);
    T_ASSERT((l.first == a) && (a->next == b) && (b->next == c) && (l.last == c));
    T_ASSERT((c->prev == b) && (b->prev == a) && (a->prev == 0));
    spv_list_remove(&l, b);
    T_ASSERT((a->next == c) && (c->prev == a));
    spv_list_insert_before(&l, a, b);
    T_ASSERT((l.first == b) && (b->next == a) && (a->prev == b));
    spv_list_remove(&l, c);
    T_ASSERT((l.last == a) && (a->next == 0));
    spv_list_remove(&l, b);
    spv_list_remove(&l, a);
    T_ASSERT((l.first == 0) && (l.last == 0));
}

TEST(spv_unique_types) {
    init();
    uint32_t f32 = spv_type_float(&mod, 32);
    T_EQ_INT(spv_type_float(&mod, 32), f32);
    T_ASSERT(spv_type_float(&mod, 64) != f32);
    uint32_t i32 = spv_type_int(&mod, true);
    uint32_t u32 = spv_type_int(&mod, false);
    T_ASSERT((i32 != u32) && (i32 != f32));
    uint32_t v3 = spv_type_vector(&mod, f32, 3);
    T_EQ_INT(spv_type_vector(&mod, f32, 3), v3);
    T_ASSERT(spv_type_vector(&mod, f32, 4) != v3);
    T_ASSERT(spv_type_vector(&mod, i32, 3) != v3);
    uint32_t p = spv_type_pointer(&mod, SPV_SC_FUNCTION, v3);
    T_EQ_INT(spv_type_pointer(&mod, SPV_SC_FUNCTION, v3), p);
    T_ASSERT(spv_type_pointer(&mod, SPV_SC_OUTPUT, v3) != p);
    T_EQ_INT(spv_type_void(&mod), spv_type_void(&mod));
    T_EQ_INT(spv_type_bool(&mod), spv_type_bool(&mod));
    // distinct types are never shared
    uint32_t s1 = spv_type_distinct(&mod, SPV_OP_TYPE_STRUCT, &f32, 1);
    uint32_t s2 = spv_type_distinct(&mod, SPV_OP_TYPE_STRUCT, &f32, 1);
    T_ASSERT(s1 != s2);
    uint32_t s3 = spv_type(&mod, SPV_OP_TYPE_STRUCT, &f32, 1);
    T_ASSERT((s3 != s1) && (s3 != s2));
    T_EQ_INT(spv_type(&mod, SPV_OP_TYPE_STRUCT, &f32, 1), s3);
    T_EQ_INT(count_ops(SPV_SEC_GLOBALS, SPV_OP_TYPE_FLOAT), 2);
    T_EQ_INT(count_ops(SPV_SEC_GLOBALS, SPV_OP_TYPE_STRUCT), 3);
}

TEST(spv_unique_constants) {
    init();
    uint32_t i3 = spv_const_int(&mod, 3);
    T_EQ_INT(spv_const_int(&mod, 3), i3);
    T_ASSERT(spv_const_int(&mod, 4) != i3);
    T_ASSERT(spv_const_uint(&mod, 3) != i3);
    uint32_t f = spv_const_float(&mod, 0.5f);
    T_EQ_INT(spv_const_float(&mod, 0.5f), f);
    T_ASSERT(spv_const_float(&mod, 1.0f) != f);
    uint32_t t = spv_const_bool(&mod, true);
    uint32_t fl = spv_const_bool(&mod, false);
    T_ASSERT(t != fl);
    T_EQ_INT(spv_def(&mod, t)->op, SPV_OP_CONSTANT_TRUE);
    T_EQ_INT(spv_def(&mod, fl)->op, SPV_OP_CONSTANT_FALSE);
    T_EQ_INT(spv_const_bool(&mod, true), t);
    spv_inst_t* c = spv_def(&mod, i3);
    T_EQ_INT(c->op, SPV_OP_CONSTANT);
    T_EQ_INT(c->type, spv_type_int(&mod, true));
    T_EQ_INT(c->ops[0], 3);
}

TEST(spv_module_insts) {
    init();
    spv_capability(&mod, SPV_CAP_SHADER);
    spv_capability(&mod, SPV_CAP_SHADER);
    T_EQ_INT(count_ops(SPV_SEC_CAPABILITY, SPV_OP_CAPABILITY), 1);
    uint32_t g = spv_glsl_ext(&mod);
    T_EQ_INT(spv_glsl_ext(&mod), g);
    T_EQ_INT(mod.glsl_ext, g);
    T_EQ_INT(count_ops(SPV_SEC_EXT_INST_IMPORT, SPV_OP_EXT_INST_IMPORT), 1);
    uint32_t id = spv_new_id(&mod);
    spv_name(&mod, id, STR(""));
    T_EQ_INT(count_ops(SPV_SEC_DEBUG, SPV_OP_NAME), 0);
    spv_name(&mod, id, STR("abcd"));
    T_EQ_INT(count_ops(SPV_SEC_DEBUG, SPV_OP_NAME), 1);
    // "abcd" + terminating zero: 2 words
    T_EQ_INT(mod.sections[SPV_SEC_DEBUG].last->num_ops, 3);
    spv_decorate1(&mod, id, SPV_DECO_LOCATION, 2);
    const spv_inst_t* d = mod.sections[SPV_SEC_ANNOTATION].last;
    T_EQ_INT(d->op, SPV_OP_DECORATE);
    T_EQ_INT(d->num_ops, 3);
    T_EQ_INT(d->ops[2], 2);
}

TEST(spv_strings) {
    spv_words_t w = { 0 };
    spv_put_str(t_arena(), &w, STR("abc"));
    T_EQ_INT(w.len, 1);
    T_EQ_INT(w.items[0], 0x00636261);
    w.len = 0;
    spv_put_str(t_arena(), &w, STR(""));
    T_EQ_INT(w.len, 1);
    T_EQ_INT(w.items[0], 0);
}

TEST(spv_id_operands_strings) {
    // OpEntryPoint: model, function id, name, interface ids; the ids after
    // the name are found for names of 1 to 5 characters (word boundaries)
    static const char* names[] = { "m", "abc", "main", "abcde" };
    for (int n = 0; n < 4; n++) {
        spv_words_t w = { 0 };
        arr_push(t_arena(), &w, 4u);    // Fragment
        arr_push(t_arena(), &w, 10u);
        spv_put_str(t_arena(), &w, str_from_cstr(names[n]));
        arr_push(t_arena(), &w, 11u);
        arr_push(t_arena(), &w, 12u);
        spv_inst_t inst = { 0 };
        inst.op = SPV_OP_ENTRY_POINT;
        inst.ops = w.items;
        inst.num_ops = w.len;
        int idx[8];
        int num = spv_id_operands(&inst, idx);
        T_EQ_INT(num, 3);
        T_EQ_INT(inst.ops[idx[0]], 10);
        T_EQ_INT(inst.ops[idx[1]], 11);
        T_EQ_INT(inst.ops[idx[2]], 12);
    }
    // OpName: one id, then the string
    spv_words_t w = { 0 };
    arr_push(t_arena(), &w, 7u);
    spv_put_str(t_arena(), &w, STR("name"));
    spv_inst_t nm = { 0 };
    nm.op = SPV_OP_NAME;
    nm.ops = w.items;
    nm.num_ops = w.len;
    int idx[8];
    T_EQ_INT(spv_id_operands(&nm, idx), 1);
    T_EQ_INT(idx[0], 0);
}

TEST(spv_blocks) {
    init();
    uint32_t vd = spv_type_void(&mod);
    uint32_t fty = spv_type(&mod, SPV_OP_TYPE_FUNCTION, &vd, 1);
    spv_func_t* f = spv_func_new(&mod, vd, fty, spv_new_id(&mod));
    uint32_t p = spv_func_param(&mod, f, spv_type_pointer(&mod, SPV_SC_FUNCTION, spv_type_float(&mod, 32)));
    T_ASSERT(f->params.first && (f->params.first->id == p));
    spv_block_t* b = spv_block_new(&mod, f, spv_new_id(&mod));
    T_ASSERT((f->first == b) && (f->last == b));
    T_ASSERT(spv_block_terminator(b) == 0);
    spv_emit(&mod, b, SPV_OP_RETURN, 0, 0, 0, 0);
    T_ASSERT(spv_block_terminator(b) && (spv_block_terminator(b)->op == SPV_OP_RETURN));
}

TEST(spv_write_header) {
    init();
    build_frag(&mod);
    spv_words_t w = { 0 };
    spv_write(&mod, t_arena(), &w);
    T_ASSERT(w.len > 5);
    T_EQ_INT(w.items[0], SPV_MAGIC);
    T_EQ_INT(w.items[1], SPV_VERSION_1_0);
    T_EQ_INT(w.items[2], SPV_GENERATOR);
    T_EQ_INT(w.items[3], mod.bound);
    T_EQ_INT(w.items[4], 0);
    // first instruction: OpCapability Shader
    T_EQ_INT(w.items[5], (2u << 16) | SPV_OP_CAPABILITY);
    T_EQ_INT(w.items[6], SPV_CAP_SHADER);
    // word counts add up to the size
    int pos = 5;
    while (pos < w.len) {
        T_ASSERT((w.items[pos] >> 16) > 0);
        pos += (int)(w.items[pos] >> 16);
    }
    T_EQ_INT(pos, w.len);
}

TEST(spv_round_trip) {
    init();
    build_frag(&mod);
    spv_words_t w1 = { 0 };
    spv_write(&mod, t_arena(), &w1);
    spv_module_t m2;
    strbuf_t err;
    sb_init(&err, t_arena());
    T_ASSERT(spv_read(&m2, t_arena(), w1.items, w1.len, &err));
    T_EQ_INT(m2.bound, mod.bound);
    T_EQ_INT(m2.glsl_ext, mod.glsl_ext);
    spv_words_t w2 = { 0 };
    spv_write(&m2, t_arena(), &w2);
    T_EQ_INT(w2.len, w1.len);
    T_ASSERT(memcmp(w1.items, w2.items, sizeof(uint32_t) * (size_t)w1.len) == 0);
    strbuf_t d1;
    strbuf_t d2;
    sb_init(&d1, t_arena());
    sb_init(&d2, t_arena());
    spv_dump(&mod, &d1);
    spv_dump(&m2, &d2);
    T_EQ_STR(sb_str(&d2), sb_str(&d1));
}

TEST(spv_read_errors) {
    init();
    build_frag(&mod);
    spv_words_t w = { 0 };
    spv_write(&mod, t_arena(), &w);
    spv_module_t m2;
    strbuf_t err;
    sb_init(&err, t_arena());
    uint32_t bad_magic[5] = { 0x12345678, SPV_VERSION_1_0, 0, 1, 0 };
    T_ASSERT(!spv_read(&m2, t_arena(), bad_magic, 5, &err));
    T_EQ_CSTR(sb_str(&err), "not a SPIR-V binary");
    sb_clear(&err);
    T_ASSERT(!spv_read(&m2, t_arena(), w.items, 4, &err));
    // last instruction (OpFunctionEnd) with a word count past the end
    sb_clear(&err);
    w.items[w.len - 1] = (3u << 16) | SPV_OP_FUNCTION_END;
    T_ASSERT(!spv_read(&m2, t_arena(), w.items, w.len, &err));
    T_ASSERT(strstr(sb_str(&err).ptr, "bad word count") != 0);
    // unknown opcode
    sb_clear(&err);
    uint32_t unknown[6] = { SPV_MAGIC, SPV_VERSION_1_0, 0, 1, 0, (1u << 16) | 0x7FFF };
    T_ASSERT(!spv_read(&m2, t_arena(), unknown, 6, &err));
    T_ASSERT(strstr(sb_str(&err).ptr, "unsupported opcode") != 0);
    // OpLoad with a word count too small for its result type and id
    sb_clear(&err);
    uint32_t short_load[7] = { SPV_MAGIC, SPV_VERSION_1_0, 0, 5, 0, (2u << 16) | SPV_OP_LOAD, 1 };
    T_ASSERT(!spv_read(&m2, t_arena(), short_load, 7, &err));
    T_ASSERT(strstr(sb_str(&err).ptr, "bad instruction OpLoad") != 0);
    // result id 0
    sb_clear(&err);
    uint32_t zero_id[7] = { SPV_MAGIC, SPV_VERSION_1_0, 0, 5, 0, (2u << 16) | SPV_OP_TYPE_VOID, 0 };
    T_ASSERT(!spv_read(&m2, t_arena(), zero_id, 7, &err));
    // id bound larger than the binary allows
    sb_clear(&err);
    uint32_t big_bound[5] = { SPV_MAGIC, SPV_VERSION_1_0, 0, 0xFFFFFFFFu, 0 };
    T_ASSERT(!spv_read(&m2, t_arena(), big_bound, 5, &err));
    T_ASSERT(strstr(sb_str(&err).ptr, "bad id bound") != 0);
}

TEST(spv_dump_text) {
    init();
    build_frag(&mod);
    strbuf_t sb;
    sb_init(&sb, t_arena());
    spv_dump(&mod, &sb);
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
    T_EQ_CSTR(sb_str(&sb), expected);
}

void suite_spirv_spv(void) {
    RUN(spv_ids);
    RUN(spv_op_table);
    RUN(spv_lists);
    RUN(spv_unique_types);
    RUN(spv_unique_constants);
    RUN(spv_module_insts);
    RUN(spv_strings);
    RUN(spv_id_operands_strings);
    RUN(spv_blocks);
    RUN(spv_write_header);
    RUN(spv_round_trip);
    RUN(spv_read_errors);
    RUN(spv_dump_text);
}
