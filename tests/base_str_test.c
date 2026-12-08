// LLM maintained
#include "test.h"

TEST(str_compare) {
    T_ASSERT(str_eq(STR("abc"), STR("abc")));
    T_ASSERT(!str_eq(STR("abc"), STR("abd")));
    T_ASSERT(!str_eq(STR("abc"), STR("ab")));
    T_ASSERT(str_eq(STR(""), str_from_cstr("")));
    T_ASSERT(str_starts_with(STR("@vs bla"), STR("@vs")));
    T_ASSERT(!str_starts_with(STR("@v"), STR("@vs")));
    T_ASSERT(str_ends_with(STR("file.glsl"), STR(".glsl")));
    T_ASSERT(str_cmp(STR("abc"), STR("abd")) < 0);
    T_ASSERT(str_cmp(STR("ab"), STR("abc")) < 0);
    T_ASSERT(str_cmp(STR("b"), STR("abc")) > 0);
    T_ASSERT(str_cmp(STR("abc"), STR("abc")) == 0);
    T_ASSERT(str_cmp(STR(""), STR("")) == 0);
}

TEST(str_trim_sub_find) {
    T_EQ_CSTR(str_trim(STR("  a b \t\r\n")), "a b");
    T_EQ_CSTR(str_trim(STR("   ")), "");
    T_EQ_CSTR(str_sub(STR("hello"), 1, 3), "ell");
    T_EQ_INT(str_find_char(STR("a/b/c"), '/'), 1);
    T_EQ_INT(str_rfind_char(STR("a/b/c"), '/'), 3);
    T_EQ_INT(str_find_char(STR("abc"), '/'), -1);
}

TEST(str_fmt_dup) {
    str_t s = str_fmt(t_arena(), "%d-%s", 42, "x");
    T_EQ_CSTR(s, "42-x");
    T_ASSERT(s.ptr[s.len] == 0);
    str_t d = str_dup(t_arena(), STR("abc"));
    T_EQ_CSTR(d, "abc");
    T_ASSERT(d.ptr[3] == 0);
}

TEST(str_ident) {
    T_ASSERT(str_is_ident(STR("_abc1")));
    T_ASSERT(!str_is_ident(STR("1abc")));
    T_ASSERT(!str_is_ident(STR("a-b")));
    T_ASSERT(!str_is_ident(STR("")));
}

TEST(strbuf_basic) {
    strbuf_t sb;
    sb_init(&sb, t_arena());
    T_EQ_CSTR(sb_str(&sb), "");
    for (int i = 0; i < 100; i++) {
        sb_putc(&sb, 'x');
    }
    sb_puts(&sb, "end");
    sb_printf(&sb, "%d", 7);
    T_EQ_INT(sb.len, 104);
    T_ASSERT(str_ends_with(sb_str(&sb), STR("xend7")));
    sb_clear(&sb);
    T_EQ_CSTR(sb_str(&sb), "");
}

void suite_base_str(void) {
    RUN(str_compare);
    RUN(str_trim_sub_find);
    RUN(str_fmt_dup);
    RUN(str_ident);
    RUN(strbuf_basic);
}
