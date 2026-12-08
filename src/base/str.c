// LLM maintained
#include "base/str.h"
#include <stdio.h>

str_t str_from_cstr(const char* s) {
    str_t r = { s, s ? (int)strlen(s) : 0 };
    return r;
}

bool str_eq(str_t a, str_t b) {
    return (a.len == b.len) && ((a.len == 0) || (0 == memcmp(a.ptr, b.ptr, (size_t)a.len)));
}

bool str_eq_cstr(str_t a, const char* b) {
    return str_eq(a, str_from_cstr(b));
}

int str_cmp(str_t a, str_t b) {
    int n = (a.len < b.len) ? a.len : b.len;
    int r = (n > 0) ? memcmp(a.ptr, b.ptr, (size_t)n) : 0;
    return (r != 0) ? r : (a.len - b.len);
}

bool str_starts_with(str_t s, str_t prefix) {
    return (s.len >= prefix.len) && ((prefix.len == 0) || (0 == memcmp(s.ptr, prefix.ptr, (size_t)prefix.len)));
}

bool str_ends_with(str_t s, str_t suffix) {
    return (s.len >= suffix.len) && ((suffix.len == 0) || (0 == memcmp(s.ptr + s.len - suffix.len, suffix.ptr, (size_t)suffix.len)));
}

str_t str_sub(str_t s, int start, int len) {
    SKCC_ASSERT((start >= 0) && (len >= 0) && ((start + len) <= s.len));
    str_t r = { s.ptr + start, len };
    return r;
}

static bool is_space(char c) {
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\n') || (c == '\v') || (c == '\f');
}

str_t str_trim(str_t s) {
    while ((s.len > 0) && is_space(s.ptr[0])) {
        s.ptr++;
        s.len--;
    }
    while ((s.len > 0) && is_space(s.ptr[s.len - 1])) {
        s.len--;
    }
    return s;
}

int str_find_char(str_t s, char c) {
    for (int i = 0; i < s.len; i++) {
        if (s.ptr[i] == c) {
            return i;
        }
    }
    return -1;
}

int str_rfind_char(str_t s, char c) {
    for (int i = s.len - 1; i >= 0; i--) {
        if (s.ptr[i] == c) {
            return i;
        }
    }
    return -1;
}

str_t str_dup(arena_t* a, str_t s) {
    char* p = (char*)arena_alloc(a, (size_t)s.len + 1);
    if (s.len > 0) {
        memcpy(p, s.ptr, (size_t)s.len);
    }
    p[s.len] = 0;
    str_t r = { p, s.len };
    return r;
}

const char* str_cstr(arena_t* a, str_t s) {
    return str_dup(a, s).ptr;
}

str_t str_vfmt(arena_t* a, const char* fmt, va_list args) {
    va_list args2;
    va_copy(args2, args);
    int len = vsnprintf(0, 0, fmt, args2);
    va_end(args2);
    SKCC_ASSERT(len >= 0);
    char* p = (char*)arena_alloc(a, (size_t)len + 1);
    vsnprintf(p, (size_t)len + 1, fmt, args);
    str_t r = { p, len };
    return r;
}

str_t str_fmt(arena_t* a, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    str_t r = str_vfmt(a, fmt, args);
    va_end(args);
    return r;
}

static bool is_alpha(char c) {
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || (c == '_');
}

bool str_is_ident(str_t s) {
    if ((s.len == 0) || !is_alpha(s.ptr[0])) {
        return false;
    }
    for (int i = 1; i < s.len; i++) {
        char c = s.ptr[i];
        if (!is_alpha(c) && !((c >= '0') && (c <= '9'))) {
            return false;
        }
    }
    return true;
}

void sb_init(strbuf_t* sb, arena_t* a) {
    memset(sb, 0, sizeof(*sb));
    sb->arena = a;
}

static void sb_reserve(strbuf_t* sb, int extra) {
    int needed = sb->len + extra + 1;
    if (needed > sb->cap) {
        int new_cap = (sb->cap < 64) ? 64 : sb->cap * 2;
        while (new_cap < needed) {
            new_cap *= 2;
        }
        sb->buf = (char*)arena_realloc(sb->arena, sb->buf, (size_t)sb->cap, (size_t)new_cap);
        sb->cap = new_cap;
    }
}

void sb_putc(strbuf_t* sb, char c) {
    sb_reserve(sb, 1);
    sb->buf[sb->len++] = c;
    sb->buf[sb->len] = 0;
}

void sb_put(strbuf_t* sb, str_t s) {
    if (s.len == 0) {
        return;
    }
    sb_reserve(sb, s.len);
    memcpy(sb->buf + sb->len, s.ptr, (size_t)s.len);
    sb->len += s.len;
    sb->buf[sb->len] = 0;
}

void sb_puts(strbuf_t* sb, const char* s) {
    sb_put(sb, str_from_cstr(s));
}

void sb_vprintf(strbuf_t* sb, const char* fmt, va_list args) {
    va_list args2;
    va_copy(args2, args);
    int len = vsnprintf(0, 0, fmt, args2);
    va_end(args2);
    SKCC_ASSERT(len >= 0);
    sb_reserve(sb, len);
    vsnprintf(sb->buf + sb->len, (size_t)len + 1, fmt, args);
    sb->len += len;
}

void sb_printf(strbuf_t* sb, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    sb_vprintf(sb, fmt, args);
    va_end(args);
}

str_t sb_str(const strbuf_t* sb) {
    str_t r = { sb->buf ? sb->buf : "", sb->len };
    return r;
}

void sb_clear(strbuf_t* sb) {
    sb->len = 0;
    if (sb->buf) {
        sb->buf[0] = 0;
    }
}
