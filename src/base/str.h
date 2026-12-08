// LLM maintained
// str: string views and a string builder.
#pragma once
#include <stdarg.h>
#include "base/arena.h"

// string view, not null-terminated unless noted
typedef struct {
    const char* ptr;
    int len;
} str_t;

#define STR(lit) ((str_t){ (lit), (int)sizeof(lit) - 1 })
// printf helper: printf("%.*s", STR_ARG(s))
#define STR_ARG(s) (s).len, (s).ptr

str_t str_from_cstr(const char* s);
bool str_eq(str_t a, str_t b);
bool str_eq_cstr(str_t a, const char* b);
// byte order like strcmp: <0, 0 or >0
int str_cmp(str_t a, str_t b);
bool str_starts_with(str_t s, str_t prefix);
bool str_ends_with(str_t s, str_t suffix);
str_t str_sub(str_t s, int start, int len);
str_t str_trim(str_t s);
// index of first c, or -1
int str_find_char(str_t s, char c);
// index of last c, or -1
int str_rfind_char(str_t s, char c);
// null-terminated copy in the arena
str_t str_dup(arena_t* a, str_t s);
const char* str_cstr(arena_t* a, str_t s);
// printf-style, result is null-terminated
str_t str_fmt(arena_t* a, const char* fmt, ...);
str_t str_vfmt(arena_t* a, const char* fmt, va_list args);
bool str_is_ident(str_t s);

// string builder in arena memory, content is always null-terminated
typedef struct {
    arena_t* arena;
    char* buf;
    int len;
    int cap;
} strbuf_t;

void sb_init(strbuf_t* sb, arena_t* a);
void sb_putc(strbuf_t* sb, char c);
void sb_put(strbuf_t* sb, str_t s);
void sb_puts(strbuf_t* sb, const char* s);
void sb_printf(strbuf_t* sb, const char* fmt, ...);
void sb_vprintf(strbuf_t* sb, const char* fmt, va_list args);
str_t sb_str(const strbuf_t* sb);
void sb_clear(strbuf_t* sb);
