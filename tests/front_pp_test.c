// LLM maintained
#include "test.h"


// preprocess, return the output as text (one line per source line)
static _skcc_str_t pp(const char* src, bool* ok) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t out = { 0 };
    *ok = _skcc_lex_run(t_arena(), &diag, _skcc_str_from_cstr(src), 0, 0, &raw);
    *ok = *ok && _skcc_pp_run(t_arena(), &diag, &raw, &out);
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_lex_dump_text(&out, &sb);
    return _skcc_str_trim(_skcc_sb_str(&sb));
}

static _skcc_str_t pp_first_error(void) {
    return (diag.msgs.len > 0) ? diag.msgs.items[0].msg : _SKCC_STR("");
}

TEST(pp_object_macro) {
    bool ok;
    T_EQ_CSTR(pp("#define N 4\nint a[N];\n", &ok), "int a[4];");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#define A B\n#define B 1\nA\n", &ok), "1");
    T_EQ_CSTR(pp("#define EMPTY\na EMPTY b\n", &ok), "a b");
}

TEST(pp_function_macro) {
    bool ok;
    T_EQ_CSTR(pp("#define SQ(x) ((x)*(x))\nSQ(a+1)\n", &ok), "((a+1)*(a+1))");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#define ADD(a, b) (a + b)\nADD(f(1, 2), 3)\n", &ok), "(f(1, 2) + 3)");
    T_EQ_CSTR(pp("#define F() 7\nF()\n", &ok), "7");
    // function-like name without '(' is not expanded
    T_EQ_CSTR(pp("#define F(x) x\nF + 1\n", &ok), "F + 1");
    // '(' after a space in the define: object-like
    T_EQ_CSTR(pp("#define G (x)\nG\n", &ok), "(x)");
    // nested: args are expanded before substitution
    T_EQ_CSTR(pp("#define N 2\n#define TWICE(x) x x\nTWICE(N)\n", &ok), "2 2");
    // call over multiple lines
    T_EQ_CSTR(pp("#define F(x) [x]\nF(\na)\n", &ok), "[a]");
}

TEST(pp_recursion_stops) {
    bool ok;
    T_EQ_CSTR(pp("#define A A + 1\nA\n", &ok), "A + 1");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#define A B\n#define B A\nA\n", &ok), "A");
    T_EQ_CSTR(pp("#define f(x) x + f(x)\nf(1)\n", &ok), "1 + f(1)");
}

TEST(pp_conditionals) {
    bool ok;
    T_EQ_CSTR(pp("#define X\n#ifdef X\na\n#else\nb\n#endif\n", &ok), "a");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#ifdef X\na\n#else\nb\n#endif\n", &ok), "b");
    T_EQ_CSTR(pp("#ifndef X\na\n#endif\n", &ok), "a");
    T_EQ_CSTR(pp("#if 0\na\n#elif 1\nb\n#elif 1\nc\n#else\nd\n#endif\n", &ok), "b");
    T_EQ_CSTR(pp("#if 0\n#if 1\na\n#else\nb\n#endif\n#else\nc\n#endif\n", &ok), "c");
    T_EQ_CSTR(pp("#define V 3\n#if V > 2 && defined(V) && !defined NOPE\nyes\n#endif\n", &ok), "yes");
    T_EQ_CSTR(pp("#if (1 + 2 * 3 == 7) && (0x10 >> 2 == 4) && (7 % 4 == 3) && (1 ? 1 : 0)\nok\n#endif\n", &ok), "ok");
    T_EQ_CSTR(pp("#if UNKNOWN\na\n#else\nb\n#endif\n", &ok), "b");
    T_EQ_CSTR(pp("#if __VERSION__ >= 450\nv\n#endif\n", &ok), "v");
    // directives in a skipped block are not run
    T_EQ_CSTR(pp("#if 0\n#error bad\n#define X 1\n#endif\nX\n", &ok), "X");
    T_ASSERT(ok);
}

TEST(pp_undef_and_redefine) {
    bool ok;
    T_EQ_CSTR(pp("#define X 1\n#undef X\nX\n", &ok), "X");
    T_ASSERT(ok);
    pp("#define X 1\n#define X 1\n", &ok);
    T_ASSERT(ok);
    pp("#define X 1\n#define X 2\n", &ok);
    T_ASSERT(!ok);
    T_EQ_CSTR(pp_first_error(), "macro 'X' redefined");
}

TEST(pp_directive_after_expansion) {
    bool ok;
    T_EQ_CSTR(pp("#define A a\nA\n#define B b\nB\n", &ok), "a\nb");
    T_ASSERT(ok);
}

TEST(pp_line_macro_and_locs) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t out = { 0 };
    T_ASSERT(_skcc_lex_run(t_arena(), &diag, _SKCC_STR("#define N 4\n\nx N __LINE__\n"), 0, 0, &raw));
    T_ASSERT(_skcc_pp_run(t_arena(), &diag, &raw, &out));
    T_EQ_INT(out.len, 4);
    T_EQ_CSTR(out.items[1].text, "4");
    T_EQ_INT(out.items[1].loc.line, 3);
    T_EQ_CSTR(out.items[2].text, "3");
    T_EQ_INT(out.items[3].kind, _SKCC_TOK_EOF);
}

TEST(pp_errors) {
    static const struct { const char* src; const char* error; } cases[] = {
        { "#if 1\na\n", "unterminated #if" },
        { "#endif\n", "#endif without #if" },
        { "#else\n", "#else without #if" },
        { "#if 1\n#else\n#else\n#endif\n", "#else without #if" },
        { "#error stop here\n", "#error stop here" },
        { "#version 450\n", "#version is not allowed (skcc sets the GLSL version of the output)" },
        { "#include \"a.glsl\"\n", "#include is not allowed (use @include)" },
        { "#foo\n", "unknown preprocessor directive '#foo'" },
        { "#define F(a, b) a\nF(1)\n", "macro 'F' expects 2 arguments, got 1" },
        { "#define F(a) a\nF(1\n", "unterminated call of macro 'F'" },
        { "#define C(a) #a\n", "'#' (stringizing) is not supported in GLSL" },
        { "#define C(a) ## a\n", "'##' can't be at the start or end of a macro" },
        { "#define C(a, b) a ## b\nC(+, /)\n", "pasting '+' and '/' does not give a valid token" },
        { "#line\n", "#line needs a line number and an optional source string number" },
        { "#line 1073741825\n", "#line number is too large (max 1073741824)" },
        { "#line 2147483647\na\nb\n", "#line number is too large (max 1073741824)" },
        { "#line 1 1073741825\n", "#line number is too large (max 1073741824)" },
        { "#line 99999999999999999999\n", "#line number is too large (max 1073741824)" },
        { "#extension GL_EXT_foo : require\n", "extension 'GL_EXT_foo' is not supported" },
        { "#extension all : enable\n", "'#extension all' allows only warn or disable" },
        { "#extension GL_ARB_gpu_shader5 : maybe\n", "unknown #extension behavior 'maybe' (must be require, enable, warn or disable)" },
        { "#extension GL_ARB_gpu_shader5\n", "invalid #extension (use: #extension name : behavior)" },
        { "#define __LINE__ 1\n", "predefined macro '__LINE__' can't be changed" },
        { "#define GL_X 1\n", "macro name 'GL_X' is reserved" },
        { "#if 1 +\n#endif\n", "invalid #if expression" },
        { "#if 1 / 0\n#endif\n", "division by zero in #if" },
        { "#if (-9223372036854775807 - 1) % 0\n#endif\n", "division by zero in #if" },
        { "#undef __VERSION__\n", "predefined macro '__VERSION__' can't be changed" },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        bool ok;
        pp(cases[i].src, &ok);
        T_ASSERT(!ok);
        T_EQ_CSTR(pp_first_error(), cases[i].error);
    }
}

// src with the n-fold repetition of rep in place of '@'
static const char* pp_repeat(const char* src, const char* rep, int n) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (const char* p = src; *p; p++) {
        if (*p == '@') {
            for (int i = 0; i < n; i++) {
                _skcc_sb_puts(&sb, rep);
            }
        } else {
            _skcc_sb_putc(&sb, *p);
        }
    }
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

TEST(pp_expansion_errors_once) {
    // an error inside a nested expansion: one error, the #if/#endif pair stays intact
    static const struct { const char* src; const char* error; } cases[] = {
        { "#define F(a, b) a\n#define Q F(1)\n#if Q\n#endif\nx\n", "macro 'F' expects 2 arguments, got 1" },
        { "#define ID(x) x\n#define F(a, b) a\n#define Q F(1)\nfloat f = ID(Q);\n", "macro 'F' expects 2 arguments, got 1" },
        { "#define ID(x) x\n#define F(a, b) a\n#define Q F(1)\n#if ID(Q)\n#endif\n", "macro 'F' expects 2 arguments, got 1" },
        { "#define P(a, b) a ## b\n#define Q P(+, /)\n#if Q\n#endif\n", "pasting '+' and '/' does not give a valid token" },
        { "#define L F(1)\n#define F(a, b) a\n#line L\n", "macro 'F' expects 2 arguments, got 1" },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        bool ok;
        pp(cases[i].src, &ok);
        T_ASSERT(!ok);
        T_EQ_INT(diag.num_errors, 1);
        T_EQ_CSTR(pp_first_error(), cases[i].error);
    }
    // a chain of macros deeper than the expansion limit in #if
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (int i = 0; i < _SKCC_PP_MAX_EXPANSION_DEPTH + 10; i++) {
        _skcc_sb_printf(&sb, "#define M%d M%d\n", i, i + 1);
    }
    _skcc_sb_puts(&sb, "#if M0\n#endif\n");
    bool ok;
    pp(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb)), &ok);
    T_ASSERT(!ok);
    T_EQ_INT(diag.num_errors, 1);
    T_EQ_CSTR(pp_first_error(), "macro expansion too deep");
}

TEST(pp_failed_conditionals) {
    // a failed #if, #ifdef or #elif takes no branch and gives no second error
    static const char* cases[] = {
        "#if 1 +\na\n#else\nb\n#endif\nc\n",
        "#if 1\n#if 1 +\na\n#endif\n#else\nb\n#endif\nc\n",
        "#ifdef\na\n#else\nb\n#endif\nc\n",
        "#ifndef A B\na\n#elif 1\nb\n#endif\nc\n",
        "#if 0\na\n#elif 1 +\nb\n#else\nd\n#endif\nc\n",
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        bool ok;
        T_EQ_CSTR(pp(cases[i], &ok), "c");
        T_ASSERT(!ok);
        T_EQ_INT(diag.num_errors, 1);
    }
    // nesting too deep: one error, the levels above the max take no branch
    bool ok;
    const int n = _SKCC_PP_MAX_COND_DEPTH + 2;
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (int i = 0; i < n; i++) {
        _skcc_sb_puts(&sb, "#if 1\n");
    }
    _skcc_sb_puts(&sb, "a\n#else\nb\n");
    for (int i = 0; i < n; i++) {
        _skcc_sb_puts(&sb, "#endif\n");
    }
    _skcc_sb_puts(&sb, "c\n");
    T_EQ_CSTR(pp(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb)), &ok), "c");
    T_ASSERT(!ok);
    T_EQ_INT(diag.num_errors, 1);
    T_EQ_CSTR(pp_first_error(), "#if nesting too deep");
}

TEST(pp_line_file_defined) {
    // __LINE__ and __FILE__ are defined macros (as in C)
    bool ok;
    T_EQ_CSTR(pp("#ifdef __LINE__\na\n#endif\n#ifdef __FILE__\nb\n#endif\n", &ok), "a\nb");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#ifndef __LINE__\na\n#else\nb\n#endif\n#if defined(__FILE__) && defined __LINE__\nc\n#endif\n", &ok), "b\nc");
    T_ASSERT(ok);
}

TEST(pp_if_expression_depth) {
    const int n = _SKCC_PARSE_MAX_DEPTH + 10;
    const char* deep[] = {
        pp_repeat("#if @1", "(", n),
        pp_repeat("#if @1\n#endif\n", "!", n),
        pp_repeat("#if @1\n#endif\n", "- ", n),
        pp_repeat("#if @1\n#endif\n", "1 ? 1 : ", n),
    };
    for (int i = 0; i < _SKCC_COUNTOF(deep); i++) {
        bool ok;
        pp(deep[i], &ok);
        T_ASSERT(!ok);
        T_EQ_CSTR(pp_first_error(), "#if expression nesting too deep");
    }
    bool ok;
    T_EQ_CSTR(pp(pp_repeat("#if @1\nyes\n#endif\n", "!!", (_SKCC_PARSE_MAX_DEPTH - 10) / 2), &ok), "yes");
    T_ASSERT(ok);
}

TEST(pp_token_pasting) {
    bool ok;
    T_EQ_CSTR(pp("#define CAT(a, b) a ## b\nCAT(foo, bar) CAT(x, 1) CAT(1, 2)\n", &ok), "foobar x1 12");
    T_ASSERT(ok);
    // operands of ## are not expanded, the result is rescanned
    T_EQ_CSTR(pp("#define N 2\n#define CAT(a, b) a ## b\nCAT(N, N)\n", &ok), "NN");
    T_EQ_CSTR(pp("#define NN 7\n#define CAT(a, b) a ## b\nCAT(N, N)\n", &ok), "7");
    T_EQ_CSTR(pp("#define V(n) vec ## n\nV(4) x;\n", &ok), "vec4 x;");
    T_EQ_CSTR(pp("#define OP(a) a ## =\nx OP(+) 1\n", &ok), "x += 1");
    T_EQ_CSTR(pp("#define OBJ a ## b\nOBJ\n", &ok), "ab");
    // C rule: args are expanded one level up, then pasted (glslang gives image1D, spec 03)
    T_EQ_CSTR(pp("#define P(t, s) t ## s\n#define M(t, s) P(t, s)\n#define A imag\n#define B e1 D\nM(A, B)\n", &ok), "image1 D");
    // empty argument: nothing to paste
    T_EQ_CSTR(pp("#define CAT(a, b) a ## b\nCAT(x, )\n", &ok), "x");
    T_ASSERT(ok);
    // empty left operand (placemarker): the right operand is not pasted onto the token before it
    T_EQ_CSTR(pp("#define F(x, y) a x ## y\nF(, b) F(c, ) F(, ) F(c, d)\n", &ok), "a b a c a a cd");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#define G(x, y, z) [x ## y ## z]\nG(, , ) G(, , 1) G(1, , ) G(, 1, ) G(1, 2, 3) G(, 1, 2)\n", &ok), "[] [1] [1] [1] [123] [12]");
    T_EQ_CSTR(pp("#define H(x) q ## x ## r\nH() H(x)\n", &ok), "qr qxr");
    T_EQ_CSTR(pp("#define K(x) a x ## b\nK()\n", &ok), "a b");
    T_ASSERT(ok);
}

TEST(pp_line_continuation) {
    // backslash-newline joins lines before tokens are made, also inside a token
    bool ok;
    T_EQ_CSTR(pp("fl\\\noat x = 1.0;\n#define A 1 +\\\n 2\nfloat y = A;\n", &ok), "float x = 1.0;\nfloat y = 1 + 2;");
    T_ASSERT(ok);
    T_EQ_CSTR(pp("#define B(x) x +\\\r\n+ 1\nB(a)\n", &ok), "a ++ 1");
    T_ASSERT(ok);
}

TEST(pp_line_directive) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t out = { 0 };
    T_ASSERT(_skcc_lex_run(t_arena(), &diag, _SKCC_STR("a\n#line 100 5\nb __LINE__ __FILE__\nc\n"), 0, 0, &raw));
    T_ASSERT(_skcc_pp_run(t_arena(), &diag, &raw, &out));
    T_EQ_INT(out.items[0].loc.line, 1);
    T_EQ_CSTR(out.items[1].text, "b");
    T_EQ_INT(out.items[1].loc.line, 100);
    T_EQ_CSTR(out.items[2].text, "100");
    T_EQ_CSTR(out.items[3].text, "5");
    T_EQ_INT(out.items[4].loc.line, 101);
    // errors after #line use the new numbers
    _skcc_diag_init(&diag, t_arena());
    raw.len = 0;
    out.len = 0;
    T_ASSERT(_skcc_lex_run(t_arena(), &diag, _SKCC_STR("#line 50\n#error x\n"), 0, 0, &raw));
    T_ASSERT(!_skcc_pp_run(t_arena(), &diag, &raw, &out));
    T_EQ_INT(diag.msgs.items[0].loc.line, 50);
}

// #if arithmetic wraps around on overflow (no undefined behaviour)
TEST(pp_if_overflow) {
    bool ok;
    static const char* cases[] = {
        "(-9223372036854775807 - 1) / -1 == -9223372036854775807 - 1",
        "(-9223372036854775807 - 1) % -1 == 0",
        "9223372036854775807 * 2 == -2",
        "9223372036854775807 + 1 == -9223372036854775807 - 1",
        "-9223372036854775807 - 2 == 9223372036854775807",
        "-(-9223372036854775807 - 1) == -9223372036854775807 - 1",
        "18446744073709551615 == -1",
        "1 << 63 == -9223372036854775807 - 1",
        "1 << 64 == 1",
        "1 << -1 == -9223372036854775807 - 1",
        "-8 >> 1 == -4",
        "-1 >> 63 == -1",
        "-8 >> 65 == -4",
        "7 / -2 == -3 && 7 % -2 == 1",
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        char src[256];
        _skcc_snprintf(src, sizeof(src), "#if %s\nyes\n#else\nno\n#endif\n", cases[i]);
        T_EQ_CSTR(pp(src, &ok), "yes");
        T_ASSERT(ok);
    }
}

TEST(pp_line_max) {
    bool ok;
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    T_ASSERT(_skcc_lex_run(t_arena(), &diag, _SKCC_STR("#line 1073741824 7\na\nb\n"), 0, 0, &raw));
    _skcc_token_arr_t out = { 0 };
    T_ASSERT(_skcc_pp_run(t_arena(), &diag, &raw, &out));
    T_ASSERT(out.len >= 2);
    T_EQ_INT(out.items[0].loc.line, 1073741824);
    T_EQ_INT(out.items[1].loc.line, 1073741825);
    pp("#line 1073741824 1073741824\nx\n", &ok);
    T_ASSERT(ok);
}

TEST(pp_extensions) {
    bool ok;
    T_EQ_CSTR(pp("#extension GL_ARB_separate_shader_objects : enable\n#extension all : warn\nx\n", &ok), "x");
    T_ASSERT(ok);
    T_EQ_INT(diag.msgs.len, 0);
    T_EQ_CSTR(pp("#extension GL_EXT_foo : enable\nx\n", &ok), "x");
    T_ASSERT(ok);
    T_EQ_INT(diag.msgs.len, 1);
    T_EQ_INT(diag.msgs.items[0].kind, _SKCC_DIAG_WARNING);
    // glslang warns also for warn and disable
    T_EQ_CSTR(pp("#extension GL_EXT_foo : warn\n#extension GL_EXT_bar : disable\nx\n", &ok), "x");
    T_ASSERT(ok);
    T_EQ_INT(diag.msgs.len, 2);
    T_EQ_INT(diag.msgs.items[1].kind, _SKCC_DIAG_WARNING);
    T_EQ_CSTR(pp("#ifdef GL_ARB_gpu_shader5\nyes\n#endif\n#if VULKAN == 100 && GL_core_profile\nvk\n#endif\n", &ok), "yes\nvk");
}

void suite_front_pp(void) {
    RUN(pp_token_pasting);
    RUN(pp_line_directive);
    RUN(pp_extensions);
    RUN(pp_failed_conditionals);
    RUN(pp_line_file_defined);
    RUN(pp_object_macro);
    RUN(pp_function_macro);
    RUN(pp_recursion_stops);
    RUN(pp_conditionals);
    RUN(pp_undef_and_redefine);
    RUN(pp_directive_after_expansion);
    RUN(pp_line_macro_and_locs);
    RUN(pp_errors);
    RUN(pp_line_continuation);
    RUN(pp_expansion_errors_once);
    RUN(pp_if_expression_depth);
    RUN(pp_if_overflow);
    RUN(pp_line_max);
}
