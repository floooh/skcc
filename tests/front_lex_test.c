// LLM maintained
#include "test.h"


static _skcc_token_arr_t lex(const char* src) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t toks = { 0 };
    _skcc_lex_run(t_arena(), &diag, _skcc_str_from_cstr(src), 0, 0, &toks);
    return toks;
}

TEST(lex_basic_tokens) {
    _skcc_token_arr_t t = lex("vec4 a = b.xyz * 2.0;");
    T_EQ_INT(t.len, 10);
    T_EQ_INT(t.items[0].kind, _SKCC_TOK_IDENT);
    T_EQ_CSTR(t.items[0].text, "vec4");
    T_EQ_INT(t.items[2].kind, _SKCC_TOK_ASSIGN);
    T_EQ_INT(t.items[4].kind, _SKCC_TOK_DOT);
    T_EQ_INT(t.items[6].kind, _SKCC_TOK_STAR);
    T_EQ_INT(t.items[7].kind, _SKCC_TOK_FLOAT_LIT);
    T_EQ_INT(t.items[8].kind, _SKCC_TOK_SEMICOLON);
    T_EQ_INT(t.items[9].kind, _SKCC_TOK_EOF);
}

TEST(lex_numbers) {
    static const struct { const char* src; _skcc_tok_kind_t kind; } cases[] = {
        { "0", _SKCC_TOK_INT_LIT }, { "123", _SKCC_TOK_INT_LIT }, { "0x1F", _SKCC_TOK_INT_LIT }, { "017", _SKCC_TOK_INT_LIT },
        { "1u", _SKCC_TOK_UINT_LIT }, { "0xFFu", _SKCC_TOK_UINT_LIT },
        { "1.0", _SKCC_TOK_FLOAT_LIT }, { ".5", _SKCC_TOK_FLOAT_LIT }, { "1.", _SKCC_TOK_FLOAT_LIT }, { "1e5", _SKCC_TOK_FLOAT_LIT },
        { "1.5e-3", _SKCC_TOK_FLOAT_LIT }, { "2.0f", _SKCC_TOK_FLOAT_LIT }, { "3F", _SKCC_TOK_FLOAT_LIT }, { "1.0lf", _SKCC_TOK_FLOAT_LIT },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        _skcc_token_arr_t t = lex(cases[i].src);
        T_EQ_INT(t.len, 2);
        T_EQ_INT(t.items[0].kind, cases[i].kind);
        T_EQ_CSTR(t.items[0].text, cases[i].src);
    }
}

TEST(lex_punct_longest_match) {
    _skcc_token_arr_t t = lex("a<<=b>>c<=d&&e||f^^g++--h##");
    int expected[] = { _SKCC_TOK_IDENT, _SKCC_TOK_SHL_ASSIGN, _SKCC_TOK_IDENT, _SKCC_TOK_SHR, _SKCC_TOK_IDENT, _SKCC_TOK_LE, _SKCC_TOK_IDENT,
        _SKCC_TOK_AND, _SKCC_TOK_IDENT, _SKCC_TOK_OR, _SKCC_TOK_IDENT, _SKCC_TOK_XOR, _SKCC_TOK_IDENT, _SKCC_TOK_INC, _SKCC_TOK_DEC, _SKCC_TOK_IDENT, _SKCC_TOK_HASHHASH, _SKCC_TOK_EOF };
    T_EQ_INT(t.len, _SKCC_COUNTOF(expected));
    for (int i = 0; i < t.len; i++) {
        T_EQ_INT(t.items[i].kind, expected[i]);
    }
}

TEST(lex_lines_and_flags) {
    _skcc_token_arr_t t = lex("a b\n  c /* x\n y */ d\n#define E \\\n  1\n");
    T_EQ_CSTR(t.items[0].text, "a");
    T_ASSERT(t.items[0].flags & _SKCC_TOKF_BOL);
    T_ASSERT(!(t.items[1].flags & _SKCC_TOKF_BOL));
    T_ASSERT(t.items[1].flags & _SKCC_TOKF_SPACE);
    T_EQ_CSTR(t.items[2].text, "c");
    T_ASSERT(t.items[2].flags & _SKCC_TOKF_BOL);
    T_EQ_INT(t.items[2].loc.line, 2);
    T_EQ_INT(t.items[2].loc.col, 3);
    // a block comment over a line end: next token starts a line
    T_EQ_CSTR(t.items[3].text, "d");
    T_EQ_INT(t.items[3].loc.line, 3);
    T_ASSERT(t.items[3].flags & _SKCC_TOKF_BOL);
    T_EQ_INT(t.items[4].kind, _SKCC_TOK_HASH);
    // line continuation: '1' is not at a line start
    T_EQ_CSTR(t.items[7].text, "1");
    T_ASSERT(!(t.items[7].flags & _SKCC_TOKF_BOL));
    T_EQ_INT(t.items[7].loc.line, 5);
}

TEST(lex_line_continuation) {
    // backslash-newline is removed before tokens are made: one token, the
    // next lines keep their line numbers and columns
    _skcc_token_arr_t t = lex("fl\\\noat x;\n+\\\r\n+ y\\\n\\\nz\nw");
    T_EQ_INT(t.len, 7);
    T_EQ_CSTR(t.items[0].text, "float");
    T_EQ_INT(t.items[0].loc.line, 1);
    T_EQ_INT(t.items[0].loc.col, 1);
    T_EQ_CSTR(t.items[1].text, "x");
    T_EQ_INT(t.items[1].loc.line, 2);
    T_EQ_INT(t.items[1].loc.col, 5);
    T_EQ_INT(t.items[3].kind, _SKCC_TOK_INC);
    T_EQ_CSTR(t.items[3].text, "++");
    T_EQ_INT(t.items[3].loc.line, 3);
    T_EQ_CSTR(t.items[4].text, "yz");
    T_EQ_INT(t.items[4].loc.line, 4);
    T_EQ_INT(t.items[4].loc.col, 3);
    T_EQ_CSTR(t.items[5].text, "w");
    T_EQ_INT(t.items[5].loc.line, 7);
    T_ASSERT(t.items[5].flags & _SKCC_TOKF_BOL);
    // in a number and a comment
    t = lex("1.\\\n5e\\\n-3 // c \\\n d\ne");
    T_EQ_INT(t.len, 3);
    T_EQ_CSTR(t.items[0].text, "1.5e-3");
    T_EQ_INT(t.items[0].kind, _SKCC_TOK_FLOAT_LIT);
    T_EQ_CSTR(t.items[1].text, "e");
    T_EQ_INT(t.items[1].loc.line, 5);
}

TEST(lex_line_map) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_src_loc_t locs[2] = { { 3, 10, 0 }, { 4, 20, 0 } };
    _skcc_token_arr_t toks = { 0 };
    T_ASSERT(_skcc_lex_run(t_arena(), &diag, _SKCC_STR("a\n  b"), locs, 2, &toks));
    T_EQ_INT(toks.items[0].loc.file, 3);
    T_EQ_INT(toks.items[0].loc.line, 10);
    T_EQ_INT(toks.items[1].loc.file, 4);
    T_EQ_INT(toks.items[1].loc.line, 20);
    T_EQ_INT(toks.items[1].loc.col, 3);
}

TEST(lex_keywords) {
    _skcc_token_arr_t t = lex("if (x) return; else discard; uniform layout vec4");
    _skcc_lex_classify_keywords(&t);
    T_EQ_INT(t.items[0].kind, _SKCC_TOK_KW_IF);
    T_EQ_INT(t.items[2].kind, _SKCC_TOK_IDENT);
    T_EQ_INT(t.items[4].kind, _SKCC_TOK_KW_RETURN);
    T_EQ_INT(t.items[6].kind, _SKCC_TOK_KW_ELSE);
    T_EQ_INT(t.items[7].kind, _SKCC_TOK_KW_DISCARD);
    T_EQ_INT(t.items[9].kind, _SKCC_TOK_KW_UNIFORM);
    T_EQ_INT(t.items[10].kind, _SKCC_TOK_KW_LAYOUT);
    T_EQ_INT(t.items[11].kind, _SKCC_TOK_IDENT);
    T_ASSERT(_skcc_tok_is_keyword(_SKCC_TOK_KW_WRITEONLY));
    T_ASSERT(!_skcc_tok_is_keyword(_SKCC_TOK_IDENT));
}

TEST(lex_other_and_unterminated) {
    _skcc_token_arr_t t = lex("a $ \"b\"");
    T_EQ_INT(t.items[1].kind, _SKCC_TOK_OTHER);
    T_EQ_INT(t.items[2].kind, _SKCC_TOK_OTHER);
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t toks = { 0 };
    T_ASSERT(!_skcc_lex_run(t_arena(), &diag, _SKCC_STR("a /* b"), 0, 0, &toks));
    T_EQ_CSTR(diag.msgs.items[0].msg, "unterminated block comment");
}

void suite_front_lex(void) {
    RUN(lex_basic_tokens);
    RUN(lex_numbers);
    RUN(lex_punct_longest_match);
    RUN(lex_lines_and_flags);
    RUN(lex_line_continuation);
    RUN(lex_line_map);
    RUN(lex_keywords);
    RUN(lex_other_and_unterminated);
}
