// LLM maintained
#include "front/lex.h"

typedef struct {
    const char* text;
    tok_kind_t kind;
} punct_t;

// longest first, so the first match wins
static const punct_t puncts[] = {
    { "<<=", TOK_SHL_ASSIGN }, { ">>=", TOK_SHR_ASSIGN },
    { "++", TOK_INC }, { "--", TOK_DEC }, { "+=", TOK_PLUS_ASSIGN }, { "-=", TOK_MINUS_ASSIGN },
    { "*=", TOK_STAR_ASSIGN }, { "/=", TOK_SLASH_ASSIGN }, { "%=", TOK_PERCENT_ASSIGN },
    { "<<", TOK_SHL }, { ">>", TOK_SHR }, { "<=", TOK_LE }, { ">=", TOK_GE },
    { "==", TOK_EQ }, { "!=", TOK_NE }, { "&&", TOK_AND }, { "||", TOK_OR }, { "^^", TOK_XOR },
    { "&=", TOK_AMP_ASSIGN }, { "|=", TOK_PIPE_ASSIGN }, { "^=", TOK_CARET_ASSIGN }, { "##", TOK_HASHHASH },
    { "(", TOK_LPAREN }, { ")", TOK_RPAREN }, { "[", TOK_LBRACKET }, { "]", TOK_RBRACKET },
    { "{", TOK_LBRACE }, { "}", TOK_RBRACE }, { ".", TOK_DOT }, { ",", TOK_COMMA },
    { ";", TOK_SEMICOLON }, { ":", TOK_COLON }, { "?", TOK_QUESTION },
    { "+", TOK_PLUS }, { "-", TOK_MINUS }, { "*", TOK_STAR }, { "/", TOK_SLASH }, { "%", TOK_PERCENT },
    { "<", TOK_LT }, { ">", TOK_GT }, { "&", TOK_AMP }, { "|", TOK_PIPE }, { "^", TOK_CARET },
    { "!", TOK_NOT }, { "~", TOK_TILDE }, { "=", TOK_ASSIGN }, { "#", TOK_HASH },
};

static const char* kind_names[TOK_NUM] = {
    "EOF", "IDENT", "INT", "UINT", "FLOAT", "OTHER",
#define X(name, text) text,
    TOK_PUNCT_LIST
#undef X
    "<kw>",
#define X(name, text) text,
    TOK_KEYWORD_LIST
#undef X
};

const char* tok_kind_name(tok_kind_t k) {
    SKCC_ASSERT((k >= 0) && (k < TOK_NUM));
    return kind_names[k];
}

static const char* reserved_words[] = {
    "common", "partition", "active", "asm", "class", "union", "enum", "typedef", "template",
    "this", "resource", "goto", "inline", "noinline", "public", "static", "extern", "external",
    "interface", "long", "short", "half", "fixed", "unsigned", "superp", "input", "output",
    "hvec2", "hvec3", "hvec4", "fvec2", "fvec3", "fvec4", "sampler3DRect", "filter", "sizeof",
    "cast", "namespace", "using",
};

bool lex_is_reserved_word(str_t s) {
    for (int i = 0; i < SKCC_COUNTOF(reserved_words); i++) {
        if (str_eq_cstr(s, reserved_words[i])) {
            return true;
        }
    }
    return false;
}

bool tok_is_keyword(tok_kind_t k) {
    return (k > TOK_KW_FIRST_) && (k < TOK_NUM);
}

static bool is_alpha(char c) {
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || (c == '_');
}

static bool is_digit(char c) {
    return (c >= '0') && (c <= '9');
}

static bool is_hex(char c) {
    return is_digit(c) || ((c >= 'a') && (c <= 'f')) || ((c >= 'A') && (c <= 'F'));
}

typedef struct {
    arena_t* a;
    diag_t* d;
    str_t text;
    const src_loc_t* line_locs;
    int num_line_locs;
    int pos;
    int line;           // 0-based line index in text
    int line_start;     // text position of the line start
} lexer_t;

static src_loc_t make_loc(const lexer_t* l, int pos) {
    src_loc_t loc;
    if (l->line_locs && (l->line < l->num_line_locs)) {
        loc = l->line_locs[l->line];
    } else {
        loc.file = DIAG_FILE_SKCC;
        loc.line = l->line + 1;
    }
    loc.col = pos - l->line_start + 1;
    return loc;
}

static char peek(const lexer_t* l, int offset) {
    int p = l->pos + offset;
    return (p < l->text.len) ? l->text.ptr[p] : 0;
}

static void new_line(lexer_t* l) {
    l->line++;
    l->line_start = l->pos;
}

// skip whitespace and comments, returns flags for the next token
static uint16_t skip_space(lexer_t* l) {
    uint16_t flags = 0;
    for (;;) {
        char c = peek(l, 0);
        if (c == '\n') {
            l->pos++;
            new_line(l);
            flags |= TOKF_BOL | TOKF_SPACE;
        } else if ((c == ' ') || (c == '\t') || (c == '\r') || (c == '\v') || (c == '\f')) {
            l->pos++;
            flags |= TOKF_SPACE;
        } else if ((c == '\\') && ((peek(l, 1) == '\n') || ((peek(l, 1) == '\r') && (peek(l, 2) == '\n')))) {
            // line continuation: next line belongs to the same logical line
            l->pos += (peek(l, 1) == '\n') ? 2 : 3;
            new_line(l);
            flags |= TOKF_SPACE;
        } else if ((c == '/') && (peek(l, 1) == '/')) {
            while ((l->pos < l->text.len) && (peek(l, 0) != '\n')) {
                l->pos++;
            }
            flags |= TOKF_SPACE;
        } else if ((c == '/') && (peek(l, 1) == '*')) {
            src_loc_t loc = make_loc(l, l->pos);
            l->pos += 2;
            for (;;) {
                if (l->pos >= l->text.len) {
                    diag_error(l->d, loc, "unterminated block comment");
                    break;
                }
                if ((peek(l, 0) == '*') && (peek(l, 1) == '/')) {
                    l->pos += 2;
                    break;
                }
                if (peek(l, 0) == '\n') {
                    l->pos++;
                    new_line(l);
                    flags |= TOKF_BOL;
                } else {
                    l->pos++;
                }
            }
            flags |= TOKF_SPACE;
        } else {
            return flags;
        }
    }
}

static tok_kind_t lex_number(lexer_t* l) {
    const char* p = l->text.ptr;
    int i = l->pos;
    int n = l->text.len;
    bool is_float = false;
    if ((p[i] == '0') && ((i + 1) < n) && ((p[i + 1] == 'x') || (p[i + 1] == 'X'))) {
        i += 2;
        while ((i < n) && is_hex(p[i])) {
            i++;
        }
    } else {
        while ((i < n) && is_digit(p[i])) {
            i++;
        }
        if ((i < n) && (p[i] == '.')) {
            is_float = true;
            i++;
            while ((i < n) && is_digit(p[i])) {
                i++;
            }
        }
        if ((i < n) && ((p[i] == 'e') || (p[i] == 'E'))) {
            int j = i + 1;
            if ((j < n) && ((p[j] == '+') || (p[j] == '-'))) {
                j++;
            }
            if ((j < n) && is_digit(p[j])) {
                is_float = true;
                i = j;
                while ((i < n) && is_digit(p[i])) {
                    i++;
                }
            }
        }
    }
    tok_kind_t kind = is_float ? TOK_FLOAT_LIT : TOK_INT_LIT;
    if (i < n) {
        if ((p[i] == 'u') || (p[i] == 'U')) {
            if (!is_float) {
                kind = TOK_UINT_LIT;
                i++;
            }
        } else if ((p[i] == 'f') || (p[i] == 'F')) {
            kind = TOK_FLOAT_LIT;
            i++;
        } else if (((p[i] == 'l') && ((i + 1) < n) && (p[i + 1] == 'f')) || ((p[i] == 'L') && ((i + 1) < n) && (p[i + 1] == 'F'))) {
            // double suffix, kept in the text, rejected by the parser
            kind = TOK_FLOAT_LIT;
            i += 2;
        }
    }
    l->pos = i;
    return kind;
}

bool lex_run(arena_t* a, diag_t* d, str_t text, const src_loc_t* line_locs, int num_line_locs, token_arr_t* out) {
    lexer_t l = { a, d, text, line_locs, num_line_locs, 0, 0, 0 };
    int num_errors = d->num_errors;
    uint16_t flags = skip_space(&l) | TOKF_BOL;
    while (l.pos < text.len) {
        token_t t;
        memset(&t, 0, sizeof(t));
        t.flags = flags;
        t.loc = make_loc(&l, l.pos);
        int start = l.pos;
        char c = peek(&l, 0);
        if (is_alpha(c)) {
            while (is_alpha(peek(&l, 0)) || is_digit(peek(&l, 0))) {
                l.pos++;
            }
            t.kind = TOK_IDENT;
        } else if (is_digit(c) || ((c == '.') && is_digit(peek(&l, 1)))) {
            t.kind = (uint16_t)lex_number(&l);
        } else {
            t.kind = TOK_OTHER;
            for (int i = 0; i < SKCC_COUNTOF(puncts); i++) {
                int len = (int)strlen(puncts[i].text);
                if (((l.pos + len) <= text.len) && (0 == memcmp(text.ptr + l.pos, puncts[i].text, (size_t)len))) {
                    t.kind = (uint16_t)puncts[i].kind;
                    l.pos += len;
                    break;
                }
            }
            if (t.kind == TOK_OTHER) {
                l.pos++;
            }
        }
        t.text = str_sub(text, start, l.pos - start);
        arr_push(a, out, t);
        flags = skip_space(&l);
    }
    token_t eof;
    memset(&eof, 0, sizeof(eof));
    eof.kind = TOK_EOF;
    eof.flags = TOKF_BOL;
    eof.loc = make_loc(&l, l.pos);
    eof.text = STR("");
    arr_push(a, out, eof);
    return d->num_errors == num_errors;
}

void lex_classify_keywords(token_arr_t* toks) {
    for (int i = 0; i < toks->len; i++) {
        token_t* t = &toks->items[i];
        if (t->kind != TOK_IDENT) {
            continue;
        }
        for (int k = TOK_KW_FIRST_ + 1; k < TOK_NUM; k++) {
            if (str_eq_cstr(t->text, kind_names[k])) {
                t->kind = (uint16_t)k;
                break;
            }
        }
    }
}

void lex_dump(const token_arr_t* toks, strbuf_t* sb) {
    for (int i = 0; i < toks->len; i++) {
        const token_t* t = &toks->items[i];
        sb_printf(sb, "%d:%d:%d %s '%.*s'%s\n", t->loc.file, t->loc.line, t->loc.col,
            tok_kind_name((tok_kind_t)t->kind), STR_ARG(t->text), (t->flags & TOKF_BOL) ? " bol" : "");
    }
}

void lex_dump_text(const token_arr_t* toks, strbuf_t* sb) {
    for (int i = 0; i < toks->len; i++) {
        const token_t* t = &toks->items[i];
        if (t->kind == TOK_EOF) {
            break;
        }
        if ((i > 0) && (t->flags & TOKF_BOL)) {
            sb_putc(sb, '\n');
        } else if ((i > 0) && (t->flags & TOKF_SPACE)) {
            sb_putc(sb, ' ');
        }
        sb_put(sb, t->text);
    }
    sb_putc(sb, '\n');
}
