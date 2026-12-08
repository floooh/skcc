// LLM maintained
// pp: GLSL preprocessor on lexer tokens (directives, conditionals,
// macro expansion). See .claude/spec/03-glsl-language.md.
#pragma once
#include "front/lex.h"

// in must end with TOK_EOF. Appends the result and a TOK_EOF to out.
bool pp_run(arena_t* a, diag_t* d, const token_arr_t* in, token_arr_t* out);
