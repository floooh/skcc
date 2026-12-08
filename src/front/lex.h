// LLM maintained
// lex: GLSL tokenizer. Produces preprocessing tokens; keywords are
// classified after preprocessing with lex_classify_keywords().
#pragma once
#include "base/diag.h"

#define TOK_PUNCT_LIST \
    X(LPAREN, "(") X(RPAREN, ")") X(LBRACKET, "[") X(RBRACKET, "]") \
    X(LBRACE, "{") X(RBRACE, "}") X(DOT, ".") X(COMMA, ",") \
    X(SEMICOLON, ";") X(COLON, ":") X(QUESTION, "?") \
    X(PLUS, "+") X(MINUS, "-") X(STAR, "*") X(SLASH, "/") X(PERCENT, "%") \
    X(INC, "++") X(DEC, "--") \
    X(PLUS_ASSIGN, "+=") X(MINUS_ASSIGN, "-=") X(STAR_ASSIGN, "*=") \
    X(SLASH_ASSIGN, "/=") X(PERCENT_ASSIGN, "%=") \
    X(SHL, "<<") X(SHR, ">>") X(SHL_ASSIGN, "<<=") X(SHR_ASSIGN, ">>=") \
    X(LT, "<") X(GT, ">") X(LE, "<=") X(GE, ">=") X(EQ, "==") X(NE, "!=") \
    X(AMP, "&") X(PIPE, "|") X(CARET, "^") X(AND, "&&") X(OR, "||") X(XOR, "^^") \
    X(NOT, "!") X(TILDE, "~") \
    X(AMP_ASSIGN, "&=") X(PIPE_ASSIGN, "|=") X(CARET_ASSIGN, "^=") X(ASSIGN, "=") \
    X(HASH, "#") X(HASHHASH, "##")

#define TOK_KEYWORD_LIST \
    X(ATTRIBUTE, "attribute") X(BREAK, "break") X(BUFFER, "buffer") X(CASE, "case") \
    X(CENTROID, "centroid") X(COHERENT, "coherent") X(CONST, "const") \
    X(CONTINUE, "continue") X(DEFAULT, "default") X(DISCARD, "discard") X(DO, "do") \
    X(ELSE, "else") X(FALSE, "false") X(FLAT, "flat") X(FOR, "for") X(HIGHP, "highp") \
    X(IF, "if") X(IN, "in") X(INOUT, "inout") X(INVARIANT, "invariant") \
    X(LAYOUT, "layout") X(LOWP, "lowp") X(MEDIUMP, "mediump") \
    X(NOPERSPECTIVE, "noperspective") X(OUT, "out") X(PATCH, "patch") \
    X(PRECISE, "precise") X(PRECISION, "precision") X(READONLY, "readonly") \
    X(RESTRICT, "restrict") X(RETURN, "return") X(SAMPLE, "sample") \
    X(SHARED, "shared") X(SMOOTH, "smooth") X(STRUCT, "struct") \
    X(SUBROUTINE, "subroutine") X(SWITCH, "switch") X(TRUE, "true") \
    X(UNIFORM, "uniform") X(VARYING, "varying") X(VOID, "void") \
    X(VOLATILE, "volatile") X(WHILE, "while") X(WRITEONLY, "writeonly")

typedef enum {
    TOK_EOF,
    TOK_IDENT,
    TOK_INT_LIT,        // decimal, octal or hex without suffix
    TOK_UINT_LIT,       // with u/U suffix
    TOK_FLOAT_LIT,      // text keeps the suffix
    TOK_OTHER,          // any other character (error in the parser)
#define X(name, text) TOK_##name,
    TOK_PUNCT_LIST
#undef X
    TOK_KW_FIRST_,
#define X(name, text) TOK_KW_##name,
    TOK_KEYWORD_LIST
#undef X
    TOK_NUM,
} tok_kind_t;

enum {
    TOKF_BOL = (1 << 0),        // first token in a line
    TOKF_SPACE = (1 << 1),      // whitespace before the token
    TOKF_NOEXPAND = (1 << 2),   // macro name that must not expand
};

typedef struct {
    uint16_t kind;      // tok_kind_t
    uint16_t flags;     // TOKF_*
    str_t text;
    src_loc_t loc;
} token_t;

typedef ARR(token_t) token_arr_t;

// tokenize text, line_locs gives the origin of each 0-based line (NULL:
// file 0, line numbers from 1). Appends tokens and a final TOK_EOF to out.
bool lex_run(arena_t* a, diag_t* d, str_t text, const src_loc_t* line_locs, int num_line_locs, token_arr_t* out);
// change TOK_IDENT tokens of keywords to TOK_KW_*
void lex_classify_keywords(token_arr_t* toks);
const char* tok_kind_name(tok_kind_t k);
// reserved word of GLSL 4.50 section 3.6 (error when used)
bool lex_is_reserved_word(str_t s);
bool tok_is_keyword(tok_kind_t k);
// one token per line: kind, text, location
void lex_dump(const token_arr_t* toks, strbuf_t* sb);
// tokens back to source text (line breaks at TOKF_BOL)
void lex_dump_text(const token_arr_t* toks, strbuf_t* sb);
