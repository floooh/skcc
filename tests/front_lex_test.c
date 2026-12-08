// LLM maintained
#include "test.h"
#include "front/lex.h"

static diag_t diag;

static token_arr_t lex(const char* src) {
    diag_init(&diag, t_arena());
    token_arr_t toks = { 0 };
    lex_run(t_arena(), &diag, str_from_cstr(src), 0, 0, &toks);
    return toks;
}

TEST(lex_basic_tokens) {
    token_arr_t t = lex("vec4 a = b.xyz * 2.0;");
    T_EQ_INT(t.len, 10);
    T_EQ_INT(t.items[0].kind, TOK_IDENT);
    T_EQ_CSTR(t.items[0].text, "vec4");
    T_EQ_INT(t.items[2].kind, TOK_ASSIGN);
    T_EQ_INT(t.items[4].kind, TOK_DOT);
    T_EQ_INT(t.items[6].kind, TOK_STAR);
    T_EQ_INT(t.items[7].kind, TOK_FLOAT_LIT);
    T_EQ_INT(t.items[8].kind, TOK_SEMICOLON);
    T_EQ_INT(t.items[9].kind, TOK_EOF);
}

TEST(lex_numbers) {
    static const struct { const char* src; tok_kind_t kind; } cases[] = {
        { "0", TOK_INT_LIT }, { "123", TOK_INT_LIT }, { "0x1F", TOK_INT_LIT }, { "017", TOK_INT_LIT },
        { "1u", TOK_UINT_LIT }, { "0xFFu", TOK_UINT_LIT },
        { "1.0", TOK_FLOAT_LIT }, { ".5", TOK_FLOAT_LIT }, { "1.", TOK_FLOAT_LIT }, { "1e5", TOK_FLOAT_LIT },
        { "1.5e-3", TOK_FLOAT_LIT }, { "2.0f", TOK_FLOAT_LIT }, { "3F", TOK_FLOAT_LIT }, { "1.0lf", TOK_FLOAT_LIT },
    };
    for (int i = 0; i < SKCC_COUNTOF(cases); i++) {
        token_arr_t t = lex(cases[i].src);
        T_EQ_INT(t.len, 2);
        T_EQ_INT(t.items[0].kind, cases[i].kind);
        T_EQ_CSTR(t.items[0].text, cases[i].src);
    }
}

TEST(lex_punct_longest_match) {
    token_arr_t t = lex("a<<=b>>c<=d&&e||f^^g++--h##");
    int expected[] = { TOK_IDENT, TOK_SHL_ASSIGN, TOK_IDENT, TOK_SHR, TOK_IDENT, TOK_LE, TOK_IDENT,
        TOK_AND, TOK_IDENT, TOK_OR, TOK_IDENT, TOK_XOR, TOK_IDENT, TOK_INC, TOK_DEC, TOK_IDENT, TOK_HASHHASH, TOK_EOF };
    T_EQ_INT(t.len, SKCC_COUNTOF(expected));
    for (int i = 0; i < t.len; i++) {
        T_EQ_INT(t.items[i].kind, expected[i]);
    }
}

TEST(lex_lines_and_flags) {
    token_arr_t t = lex("a b\n  c /* x\n y */ d\n#define E \\\n  1\n");
    T_EQ_CSTR(t.items[0].text, "a");
    T_ASSERT(t.items[0].flags & TOKF_BOL);
    T_ASSERT(!(t.items[1].flags & TOKF_BOL));
    T_ASSERT(t.items[1].flags & TOKF_SPACE);
    T_EQ_CSTR(t.items[2].text, "c");
    T_ASSERT(t.items[2].flags & TOKF_BOL);
    T_EQ_INT(t.items[2].loc.line, 2);
    T_EQ_INT(t.items[2].loc.col, 3);
    // a block comment over a line end: next token starts a line
    T_EQ_CSTR(t.items[3].text, "d");
    T_EQ_INT(t.items[3].loc.line, 3);
    T_ASSERT(t.items[3].flags & TOKF_BOL);
    T_EQ_INT(t.items[4].kind, TOK_HASH);
    // line continuation: '1' is not at a line start
    T_EQ_CSTR(t.items[7].text, "1");
    T_ASSERT(!(t.items[7].flags & TOKF_BOL));
    T_EQ_INT(t.items[7].loc.line, 5);
}

TEST(lex_line_map) {
    diag_init(&diag, t_arena());
    src_loc_t locs[2] = { { 3, 10, 0 }, { 4, 20, 0 } };
    token_arr_t toks = { 0 };
    T_ASSERT(lex_run(t_arena(), &diag, STR("a\n  b"), locs, 2, &toks));
    T_EQ_INT(toks.items[0].loc.file, 3);
    T_EQ_INT(toks.items[0].loc.line, 10);
    T_EQ_INT(toks.items[1].loc.file, 4);
    T_EQ_INT(toks.items[1].loc.line, 20);
    T_EQ_INT(toks.items[1].loc.col, 3);
}

TEST(lex_keywords) {
    token_arr_t t = lex("if (x) return; else discard; uniform layout vec4");
    lex_classify_keywords(&t);
    T_EQ_INT(t.items[0].kind, TOK_KW_IF);
    T_EQ_INT(t.items[2].kind, TOK_IDENT);
    T_EQ_INT(t.items[4].kind, TOK_KW_RETURN);
    T_EQ_INT(t.items[6].kind, TOK_KW_ELSE);
    T_EQ_INT(t.items[7].kind, TOK_KW_DISCARD);
    T_EQ_INT(t.items[9].kind, TOK_KW_UNIFORM);
    T_EQ_INT(t.items[10].kind, TOK_KW_LAYOUT);
    T_EQ_INT(t.items[11].kind, TOK_IDENT);
    T_ASSERT(tok_is_keyword(TOK_KW_WRITEONLY));
    T_ASSERT(!tok_is_keyword(TOK_IDENT));
}

TEST(lex_other_and_unterminated) {
    token_arr_t t = lex("a $ \"b\"");
    T_EQ_INT(t.items[1].kind, TOK_OTHER);
    T_EQ_INT(t.items[2].kind, TOK_OTHER);
    diag_init(&diag, t_arena());
    token_arr_t toks = { 0 };
    T_ASSERT(!lex_run(t_arena(), &diag, STR("a /* b"), 0, 0, &toks));
    T_EQ_CSTR(diag.msgs.items[0].msg, "unterminated block comment");
}

void suite_front_lex(void) {
    RUN(lex_basic_tokens);
    RUN(lex_numbers);
    RUN(lex_punct_longest_match);
    RUN(lex_lines_and_flags);
    RUN(lex_line_map);
    RUN(lex_keywords);
    RUN(lex_other_and_unterminated);
}
