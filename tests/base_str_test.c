// LLM maintained
#include "test.h"
#include <locale.h>

TEST(str_compare) {
    T_ASSERT(_skcc_str_eq(_SKCC_STR("abc"), _SKCC_STR("abc")));
    T_ASSERT(!_skcc_str_eq(_SKCC_STR("abc"), _SKCC_STR("abd")));
    T_ASSERT(!_skcc_str_eq(_SKCC_STR("abc"), _SKCC_STR("ab")));
    T_ASSERT(_skcc_str_eq(_SKCC_STR(""), _skcc_str_from_cstr("")));
    T_ASSERT(_skcc_str_starts_with(_SKCC_STR("@vs bla"), _SKCC_STR("@vs")));
    T_ASSERT(!_skcc_str_starts_with(_SKCC_STR("@v"), _SKCC_STR("@vs")));
    T_ASSERT(_skcc_str_ends_with(_SKCC_STR("file.glsl"), _SKCC_STR(".glsl")));
    T_ASSERT(_skcc_str_cmp(_SKCC_STR("abc"), _SKCC_STR("abd")) < 0);
    T_ASSERT(_skcc_str_cmp(_SKCC_STR("ab"), _SKCC_STR("abc")) < 0);
    T_ASSERT(_skcc_str_cmp(_SKCC_STR("b"), _SKCC_STR("abc")) > 0);
    T_ASSERT(_skcc_str_cmp(_SKCC_STR("abc"), _SKCC_STR("abc")) == 0);
    T_ASSERT(_skcc_str_cmp(_SKCC_STR(""), _SKCC_STR("")) == 0);
}

TEST(str_trim_sub_find) {
    T_EQ_CSTR(_skcc_str_trim(_SKCC_STR("  a b \t\r\n")), "a b");
    T_EQ_CSTR(_skcc_str_trim(_SKCC_STR("   ")), "");
    T_EQ_CSTR(_skcc_str_sub(_SKCC_STR("hello"), 1, 3), "ell");
    T_EQ_INT(_skcc_str_find_char(_SKCC_STR("a/b/c"), '/'), 1);
    T_EQ_INT(_skcc_str_rfind_char(_SKCC_STR("a/b/c"), '/'), 3);
    T_EQ_INT(_skcc_str_find_char(_SKCC_STR("abc"), '/'), -1);
}

TEST(str_fmt_dup) {
    _skcc_str_t s = _skcc_str_fmt(t_arena(), "%d-%s", 42, "x");
    T_EQ_CSTR(s, "42-x");
    T_ASSERT(s.ptr[s.len] == 0);
    _skcc_str_t d = _skcc_str_dup(t_arena(), _SKCC_STR("abc"));
    T_EQ_CSTR(d, "abc");
    T_ASSERT(d.ptr[3] == 0);
}

TEST(str_ident) {
    T_ASSERT(_skcc_str_is_ident(_SKCC_STR("_abc1")));
    T_ASSERT(!_skcc_str_is_ident(_SKCC_STR("1abc")));
    T_ASSERT(!_skcc_str_is_ident(_SKCC_STR("a-b")));
    T_ASSERT(!_skcc_str_is_ident(_SKCC_STR("")));
}

TEST(strbuf_basic) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    T_EQ_CSTR(_skcc_sb_str(&sb), "");
    for (int i = 0; i < 100; i++) {
        _skcc_sb_putc(&sb, 'x');
    }
    _skcc_sb_puts(&sb, "end");
    _skcc_sb_printf(&sb, "%d", 7);
    T_EQ_INT(sb.len, 104);
    T_ASSERT(_skcc_str_ends_with(_skcc_sb_str(&sb), _SKCC_STR("xend7")));
    _skcc_sb_clear(&sb);
    T_EQ_CSTR(_skcc_sb_str(&sb), "");
}

// numbers use '.' in every C locale (LC_NUMERIC of the host app)
TEST(str_numbers_locale) {
    T_ASSERT(_skcc_str_to_double(t_arena(), _SKCC_STR("1.5")) == 1.5);
    if (!setlocale(LC_NUMERIC, "de_DE.UTF-8") && !setlocale(LC_NUMERIC, "de_DE")) {
        return;     // no German locale on this system
    }
    char dp = _skcc_decimal_point();
    double d = _skcc_str_to_double(t_arena(), _SKCC_STR("1.5"));
    double e = _skcc_str_to_double(t_arena(), _SKCC_STR("2.5e-3"));
    char buf[32];
    _skcc_snprintf(buf, sizeof(buf), "%.2f", 0.25);
    _skcc_fix_decimal_point(buf);
    setlocale(LC_NUMERIC, "C");
    T_ASSERT(dp == ',');
    T_ASSERT(d == 1.5);
    T_ASSERT(e == 2.5e-3);
    T_EQ_CSTR(_skcc_str_from_cstr(buf), "0.25");
}

void suite_base_str(void) {
    RUN(str_compare);
    RUN(str_trim_sub_find);
    RUN(str_fmt_dup);
    RUN(str_ident);
    RUN(strbuf_basic);
    RUN(str_numbers_locale);
}
