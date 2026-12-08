// LLM maintained
// parse: recursive descent parser for the complete GLSL 4.50 grammar
// (section 9) with Vulkan changes. See .claude/spec/03-glsl-language.md.
#pragma once
#include "front/ast.h"
#include "front/lex.h"

// toks: preprocessed tokens with keywords classified (lex_classify_keywords),
// ending with TOK_EOF. Always returns an AST_ROOT node; check the diag
// for errors.
ast_node_t* parse_run(arena_t* a, diag_t* d, const token_arr_t* toks);
