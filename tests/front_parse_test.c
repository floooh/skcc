// LLM maintained
// Parser coverage tests: one test per grammar area of the GLSL 4.50 spec section 9.
#include "test.h"


// lex + pp + parse, returns the AST dump without the 'root' line,
// each line without the 2-space root indent
static _skcc_str_t parse_parse(const char* src) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t toks = { 0 };
    _skcc_lex_run(t_arena(), &diag, _skcc_str_from_cstr(src), 0, 0, &raw);
    _skcc_pp_run(t_arena(), &diag, &raw, &toks);
    _skcc_lex_classify_keywords(&toks);
    _skcc_ast_node_t* root = _skcc_parse_run(t_arena(), &diag, &toks);
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (int i = 0; i < root->list.len; i++) {
        _skcc_strbuf_t tmp;
        _skcc_sb_init(&tmp, t_arena());
        _skcc_ast_dump(root->list.items[i], &tmp);
        _skcc_sb_put(&sb, _skcc_sb_str(&tmp));
    }
    return _skcc_str_trim(_skcc_sb_str(&sb));
}

// parse a function body, returns the dump of its statements (indent removed)
static _skcc_str_t body(const char* stmts) {
    _skcc_str_t src = _skcc_str_fmt(t_arena(), "void f() {\n%s\n}\n", stmts);
    _skcc_str_t d = parse_parse(src.ptr);
    // drop the 'func void f ()' line and 2 spaces of indent per line
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    int nl = _skcc_str_find_char(d, '\n');
    if (nl < 0) {
        return _SKCC_STR("");
    }
    _skcc_str_t rest = _skcc_str_sub(d, nl + 1, d.len - nl - 1);
    int line_start = 0;
    for (int i = 0; i <= rest.len; i++) {
        if ((i == rest.len) || (rest.ptr[i] == '\n')) {
            _skcc_str_t line = _skcc_str_sub(rest, line_start, i - line_start);
            if (_skcc_str_starts_with(line, _SKCC_STR("  "))) {
                line = _skcc_str_sub(line, 2, line.len - 2);
            }
            _skcc_sb_put(&sb, line);
            if (i < rest.len) {
                _skcc_sb_putc(&sb, '\n');
            }
            line_start = i + 1;
        }
    }
    return _skcc_sb_str(&sb);
}

// dump of one expression statement
static _skcc_str_t parse_expr(const char* e) {
    return body(_skcc_str_fmt(t_arena(), "%s;", e).ptr);
}

static _skcc_str_t parse_first_error(void) {
    return (diag.msgs.len > 0) ? _skcc_diag_format(&diag, &diag.msgs.items[0], t_arena()) : _SKCC_STR("");
}

#define T_NO_ERRORS() T_EQ_STR(parse_first_error(), _SKCC_STR(""))

TEST(parse_binary_precedence) {
    T_EQ_CSTR(parse_expr("a + b * c"), "(+ a (* b c))");
    T_EQ_CSTR(parse_expr("a * b + c"), "(+ (* a b) c)");
    T_EQ_CSTR(parse_expr("a - b - c"), "(- (- a b) c)");
    T_EQ_CSTR(parse_expr("a / b % c"), "(% (/ a b) c)");
    T_EQ_CSTR(parse_expr("a << 1 + 2"), "(<< a (+ 1 2))");
    T_EQ_CSTR(parse_expr("a < b == c > d"), "(== (< a b) (> c d))");
    T_EQ_CSTR(parse_expr("a & b ^ c | d"), "(| (^ (& a b) c) d)");
    T_EQ_CSTR(parse_expr("a == b & c"), "(& (== a b) c)");
    T_EQ_CSTR(parse_expr("a || b ^^ c && d"), "(|| a (^^ b (&& c d)))");
    T_EQ_CSTR(parse_expr("a <= b && c >= d || e != f"), "(|| (&& (<= a b) (>= c d)) (!= e f))");
    T_EQ_CSTR(parse_expr("(a + b) * c"), "(* (+ a b) c)");
    T_NO_ERRORS();
}

TEST(parse_unary_postfix) {
    T_EQ_CSTR(parse_expr("-a * b"), "(* (u- a) b)");
    T_EQ_CSTR(parse_expr("!~+a"), "(u! (u~ (u+ a)))");
    T_EQ_CSTR(parse_expr("++a"), "(u++ a)");
    T_EQ_CSTR(parse_expr("a++ + --b"), "(+ (p++ a) (u-- b))");
    T_EQ_CSTR(parse_expr("-a.x[2]++"), "(u- (p++ ([] (. a x) 2)))");
    T_EQ_CSTR(parse_expr("a - -b"), "(- a (u- b))");
    T_NO_ERRORS();
}

TEST(parse_ternary_assign_comma) {
    T_EQ_CSTR(parse_expr("a ? b : c ? d : e"), "(?: a b (?: c d e))");
    T_EQ_CSTR(parse_expr("a ? b, c : d"), "(?: a (, b c) d)");
    T_EQ_CSTR(parse_expr("x = a ? b : c"), "(= x (?: a b c))");
    T_EQ_CSTR(parse_expr("a = b = c"), "(= a (= b c))");
    T_EQ_CSTR(parse_expr("a += b -= c"), "(+= a (-= b c))");
    T_EQ_CSTR(parse_expr("a *= 2, b /= 3, c %= 4"), "(, (, (*= a 2) (/= b 3)) (%= c 4))");
    T_EQ_CSTR(parse_expr("a <<= 1"), "(<<= a 1)");
    T_EQ_CSTR(parse_expr("a >>= 1"), "(>>= a 1)");
    T_EQ_CSTR(parse_expr("a &= b |= c ^= d"), "(&= a (|= b (^= c d)))");
    T_NO_ERRORS();
}

TEST(parse_literals_and_calls) {
    T_EQ_CSTR(parse_expr("f(1, 2u, 3.0, 4.0lf, true, false)"), "(call f 1 2u 3.0 4.0lf true false)");
    T_EQ_CSTR(parse_expr("f()"), "(call f)");
    T_EQ_CSTR(parse_expr("f(void)"), "(call f)");
    T_EQ_CSTR(parse_expr("f(g(a), b)"), "(call f (call g a) b)");
    T_NO_ERRORS();
}

TEST(parse_constructors) {
    T_EQ_CSTR(parse_expr("vec4(1.0, v.xy, 0)"), "(ctor vec4 1.0 (. v xy) 0)");
    T_EQ_CSTR(parse_expr("mat2x3(1)"), "(ctor mat2x3 1)");
    T_EQ_CSTR(parse_expr("float[3](1.0, 2.0, 3.0)"), "(ctor float[3] 1.0 2.0 3.0)");
    T_EQ_CSTR(parse_expr("float[](1.0, 2.0)"), "(ctor float[] 1.0 2.0)");
    T_EQ_CSTR(parse_expr("vec2[2][](vec2[2](a, b))"), "(ctor vec2[2][] (ctor vec2[2] a b))");
    T_EQ_CSTR(parse_expr("sampler2DShadow(tex, smp)"), "(ctor sampler2DShadow tex smp)");
    T_EQ_CSTR(parse_expr("dmat4(1.0lf)"), "(ctor dmat4 1.0lf)");
    T_EQ_CSTR(body("struct S { float x; }; S s = S(1.0);"), "struct S\n  var float x\nvar S s = (ctor S 1.0)");
    T_NO_ERRORS();
}

TEST(parse_postfix_chains) {
    T_EQ_CSTR(parse_expr("a[i].b.xyz[1]"), "([] (. (. ([] a i) b) xyz) 1)");
    T_EQ_CSTR(parse_expr("a.length()"), "(.length() a)");
    T_EQ_CSTR(parse_expr("a[0].length() + m[1].length()"), "(+ (.length() ([] a 0)) (.length() ([] m 1)))");
    T_EQ_CSTR(parse_expr("f().x"), "(. (call f) x)");
    T_EQ_CSTR(parse_expr("vec4(1).wzyx"), "(. (ctor vec4 1) wzyx)");
    T_NO_ERRORS();
}

TEST(parse_global_vars) {
    T_EQ_CSTR(parse_parse("layout(location=0) in vec4 pos;"), "var layout(location=0) in vec4 pos");
    T_EQ_CSTR(parse_parse("layout(location = 0, index = 1) out vec4 c;"), "var layout(location=0,index=1) out vec4 c");
    T_EQ_CSTR(parse_parse("flat out int a, b[2];"), "var out flat int a\nvar out flat int b[2]");
    T_EQ_CSTR(parse_parse("const float a = 1.0, b = a * 2.0;"), "var const float a = 1.0\nvar const float b = (* a 2.0)");
    T_EQ_CSTR(parse_parse("shared vec4 s[64];"), "var shared vec4 s[64]");
    T_EQ_CSTR(parse_parse("centroid noperspective in vec2 uv;"), "var in noperspective centroid vec2 uv");
    T_EQ_CSTR(parse_parse("sample in vec2 uv2;"), "var in sample vec2 uv2");
    T_EQ_CSTR(parse_parse("layout(binding=0, set=1) uniform texture2D tex;"), "var layout(binding=0,set=1) uniform texture2D tex");
    T_EQ_CSTR(parse_parse("layout(binding=1, rgba8) writeonly uniform image2D img;"), "var layout(binding=1,rgba8) uniform writeonly image2D img");
    T_EQ_CSTR(parse_parse("layout(input_attachment_index=0, set=0, binding=0) uniform subpassInput sp;"),
        "var layout(input_attachment_index=0,set=0,binding=0) uniform subpassInput sp");
    T_EQ_CSTR(parse_parse("layout(constant_id=3) const int N = 4;"), "var layout(constant_id=3) const int N = 4");
    T_EQ_CSTR(parse_parse("highp vec4 a; mediump float b; lowp int c;"), "var highp vec4 a\nvar mediump float b\nvar lowp int c");
    T_EQ_CSTR(parse_parse("invariant precise out vec4 v;"), "var out invariant precise vec4 v");
    T_NO_ERRORS();
}

TEST(parse_arrays) {
    T_EQ_CSTR(parse_parse("float a[2][3];"), "var float a[2][3]");
    T_EQ_CSTR(parse_parse("float[2] a[3];"), "var float[2] a[3]");
    T_EQ_CSTR(parse_parse("float[4][2] b;"), "var float[4][2] b");
    T_EQ_CSTR(parse_parse("const int N = 2; float c[N * 2];"), "var const int N = 2\nvar float c[(* N 2)]");
    T_EQ_CSTR(parse_parse("float d[];"), "var float d[]");
    T_EQ_CSTR(parse_parse("const vec2 p[] = { vec2(0), vec2(1), };"), "var const vec2 p[] = {(ctor vec2 0) (ctor vec2 1)}");
    T_EQ_CSTR(parse_parse("const float m[2][2] = { { 1.0, 2.0 }, { 3.0, 4.0 } };"), "var const float m[2][2] = {{1.0 2.0} {3.0 4.0}}");
    T_NO_ERRORS();
}

TEST(parse_structs) {
    T_EQ_CSTR(parse_parse("struct S { float a, b[2]; vec4 c; };"), "struct S\n  var float a\n  var float b[2]\n  var vec4 c");
    T_EQ_CSTR(parse_parse("struct S { float a; } s1, s2[2];"), "struct S\n  var float a\nvar S s1\nvar S s2[2]");
    T_EQ_CSTR(parse_parse("struct { float a; } s;"), "var struct{var float a} s");
    T_EQ_CSTR(parse_parse("struct A { float x; }; struct B { A a[2]; };"), "struct A\n  var float x\nstruct B\n  var A a[2]");
    T_EQ_CSTR(parse_parse("struct S { highp float x; };"), "struct S\n  var highp float x");
    // local struct, and a variable hiding the struct name in an inner scope
    T_EQ_CSTR(body("struct T { int i; };\nT t;\n{ int T = 1; T = 2; }"),
        "struct T\n  var int i\nvar T t\n{\n  var int T = 1\n  (= T 2)");
    T_NO_ERRORS();
}

TEST(parse_interface_blocks) {
    T_EQ_CSTR(parse_parse("layout(binding=0) uniform params { mat4 mvp; vec4 c; };"),
        "iface layout(binding=0) uniform params\n  var mat4 mvp\n  var vec4 c");
    T_EQ_CSTR(parse_parse("layout(std430, binding=1) readonly buffer ssbo { int n; vec4 items[]; } buf;"),
        "iface layout(std430,binding=1) buffer readonly ssbo buf\n  var int n\n  var vec4 items[]");
    T_EQ_CSTR(parse_parse("out Data { flat int id; vec2 uv; } outs[2];"), "iface out Data outs[2]\n  var flat int id\n  var vec2 uv");
    T_EQ_CSTR(parse_parse("layout(push_constant) uniform pc { layout(offset=16) vec4 v; } consts;"),
        "iface layout(push_constant) uniform pc consts\n  var layout(offset=16) vec4 v");
    T_EQ_CSTR(parse_parse("out gl_PerVertex { vec4 gl_Position; float gl_PointSize; };"),
        "iface out gl_PerVertex\n  var vec4 gl_Position\n  var float gl_PointSize");
    T_EQ_CSTR(parse_parse("layout(shared, row_major) uniform U { mat4 m; };"), "iface layout(shared,row_major) uniform U\n  var mat4 m");
    T_EQ_CSTR(parse_parse("coherent volatile restrict buffer B { uint x; };"), "iface buffer coherent volatile restrict B\n  var uint x");
    T_NO_ERRORS();
}

TEST(parse_defaults_and_redecls) {
    T_EQ_CSTR(parse_parse("layout(local_size_x=64, local_size_y=1, local_size_z=1) in;"), "layout_default layout(local_size_x=64,local_size_y=1,local_size_z=1) in");
    T_EQ_CSTR(parse_parse("layout(local_size_x_id=0) in;"), "layout_default layout(local_size_x_id=0) in");
    T_EQ_CSTR(parse_parse("layout(std140) uniform;"), "layout_default layout(std140) uniform");
    T_EQ_CSTR(parse_parse("layout(early_fragment_tests) in;"), "layout_default layout(early_fragment_tests) in");
    T_EQ_CSTR(parse_parse("invariant gl_Position;"), "redecl invariant gl_Position");
    T_EQ_CSTR(parse_parse("precise a, b;"), "redecl precise a\nredecl precise b");
    T_EQ_CSTR(parse_parse("precision highp float; precision mediump sampler2D;"), "precision highp float\nprecision mediump sampler2D");
    T_NO_ERRORS();
}

TEST(parse_functions) {
    T_EQ_CSTR(parse_parse("float f(float x);"), "proto float f (float x)");
    T_EQ_CSTR(parse_parse("void g(void) { }"), "func void g ()");
    T_EQ_CSTR(parse_parse("vec4 h(in vec4 a, out float b, inout int c[2], const float d) { return a; }"),
        "func vec4 h (in vec4 a, out float b, inout int c[2], const float d)\n  return a");
    T_EQ_CSTR(parse_parse("float k(float, int);"), "proto float k (float, int)");
    T_EQ_CSTR(parse_parse("float[2] arr() { return float[2](1.0, 2.0); }"), "func float[2] arr ()\n  return (ctor float[2] 1.0 2.0)");
    T_EQ_CSTR(parse_parse("highp float p(readonly image2D img) { return 1.0; }"), "func highp float p (readonly image2D img)\n  return 1.0");
    T_EQ_CSTR(parse_parse("struct S { int i; }; S mk(S s) { return s; }"), "struct S\n  var int i\nfunc S mk (S s)\n  return s");
    T_NO_ERRORS();
}

TEST(parse_if_else) {
    T_EQ_CSTR(body("if (a) b = 1;"), "if a\n  (= b 1)");
    T_EQ_CSTR(body("if (a) { b = 1; } else { b = 2; }"), "if a\n  {\n    (= b 1)\nelse\n  {\n    (= b 2)");
    // dangling else belongs to the inner if
    T_EQ_CSTR(body("if (a) if (b) x = 1; else x = 2;"), "if a\n  if b\n    (= x 1)\n  else\n    (= x 2)");
    T_EQ_CSTR(body("if (a) x = 1; else if (b) x = 2; else x = 3;"), "if a\n  (= x 1)\nelse\n  if b\n    (= x 2)\n  else\n    (= x 3)");
    T_NO_ERRORS();
}

TEST(parse_loops) {
    T_EQ_CSTR(body("for (int i = 0; i < 4; i++) x += i;"), "for (var int i = 0; (< i 4); (p++ i))\n  (+= x i)");
    T_EQ_CSTR(body("for (;;) break;"), "for (; ; )\n  break");
    T_EQ_CSTR(body("for (i = 0, j = 1; ; ) { continue; }"), "for ((, (= i 0) (= j 1)); ; )\n  {\n    continue");
    T_EQ_CSTR(body("for (int i = 0, j = 2; bool b = i < j; i++) {}"), "for (var int i = 0, var int j = 2; var bool b = (< i j); (p++ i))\n  {");
    T_EQ_CSTR(body("while (x > 0) x--;"), "while (> x 0)\n  (p-- x)");
    T_EQ_CSTR(body("while (bool b = f()) { }"), "while var bool b = (call f)\n  {");
    T_EQ_CSTR(body("do { x++; } while (x < 10);"), "do\n  {\n    (p++ x)\nwhile (< x 10)");
    T_NO_ERRORS();
}

TEST(parse_switch) {
    T_EQ_CSTR(body("switch (i) { case 0: x = 1; case 1: case 2: { x = 2; break; } default: x = 3; }"),
        "switch i\n  case 0\n  (= x 1)\n  case 1\n  case 2\n  {\n    (= x 2)\n    break\n  default\n  (= x 3)");
    T_NO_ERRORS();
}

TEST(parse_jumps_and_misc_statements) {
    T_EQ_CSTR(body("return;"), "return");
    T_EQ_CSTR(body("discard;"), "discard");
    T_EQ_CSTR(body(";;"), ";\n;");
    T_EQ_CSTR(body("{ { x = 1; } }"), "{\n  {\n    (= x 1)");
    T_EQ_CSTR(body("const int n = 2; float a[n];"), "var const int n = 2\nvar float a[n]");
    T_EQ_CSTR(body("vec4 v = vec4(1); v.x = 2.0;"), "var vec4 v = (ctor vec4 1)\n(= (. v x) 2.0)");
    T_EQ_CSTR(body("precision highp float;"), "precision highp float");
    T_EQ_CSTR(body("barrier();"), "(call barrier)");
    T_NO_ERRORS();
}

typedef struct {
    const char* src;
    const char* error;
} parse_err_case_t;

TEST(parse_errors) {
    static const parse_err_case_t cases[] = {
        { "float a", "<skcc>:1:8: error: expected ';' but found end of shader" },
        { "float a\nfloat b;", "<skcc>:2:1: error: expected ';' but found 'float'" },
        { "Foo a;", "<skcc>:1:1: error: unknown type 'Foo'" },
        { "in Foo a;", "<skcc>:1:4: error: unknown type 'Foo'" },
        { "float class;", "<skcc>:1:7: error: 'class' is a reserved word" },
        { "attribute vec4 a;", "<skcc>:1:1: error: 'attribute' is not available in GLSL 4.50 core (use 'in')" },
        { "varying vec4 a;", "<skcc>:1:1: error: 'varying' is not available in GLSL 4.50 core (use 'in' or 'out')" },
        { "subroutine void f();", "<skcc>:1:1: error: subroutines are not available in Vulkan GLSL" },
        { "layout(binding=0) uniform atomic_uint c;", "<skcc>:1:27: error: atomic_uint is not available in Vulkan GLSL" },
        { "void f(struct S { int i; } s);", "<skcc>:1:8: error: struct definition not allowed here" },
        { "void f() { void g() {} }", "<skcc>:1:21: error: function definitions are only allowed at global scope" },
        { "struct S { float a = 1.0; };", "<skcc>:1:20: error: struct and block members can't have initializers" },
        { "struct S { };", "<skcc>:1:8: error: struct needs at least one member" },
        { "precision float;", "<skcc>:1:1: error: precision statement needs one precision qualifier (highp, mediump, lowp)" },
        { "void f() { x = ; }", "<skcc>:1:16: error: expected an expression but found ';'" },
        { "void f() { a.1; }", "<skcc>:1:13: error: expected ';' but found '.1'" },
        { "void f() { if a {} }", "<skcc>:1:15: error: expected '(' but found 'a'" },
        { "x = 1;", "<skcc>:1:1: error: expected a declaration but found 'x'" },
        { "layout(1) in;", "<skcc>:1:8: error: expected a layout qualifier name but found '1'" },
        { "void f() { f(1, ); }", "<skcc>:1:17: error: expected an expression but found ')'" },
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        parse_parse(cases[i].src);
        T_EQ_CSTR(parse_first_error(), cases[i].error);
    }
}

TEST(parse_error_recovery) {
    // one error per broken declaration or statement, parsing goes on
    _skcc_str_t d = parse_parse("float a\nvec4 b;\nvoid f() { x = ; y = 1; z = ; }\nint c;\n");
    T_EQ_INT(diag.num_errors, 3);
    T_ASSERT(_skcc_str_ends_with(d, _SKCC_STR("var int c")));
    T_EQ_INT(diag.msgs.items[1].loc.line, 3);
}

TEST(parse_nesting_limit) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "void f() { x = ");
    for (int i = 0; i < 300; i++) {
        _skcc_sb_putc(&sb, '(');
    }
    _skcc_sb_puts(&sb, "1");
    for (int i = 0; i < 300; i++) {
        _skcc_sb_putc(&sb, ')');
    }
    _skcc_sb_puts(&sb, "; }");
    parse_parse(sb.buf);
    T_ASSERT(diag.num_errors >= 1);
    T_ASSERT(_skcc_str_ends_with(parse_first_error(), _SKCC_STR("nesting too deep")));
}

// pre, n times a, mid, n times b, post
static const char* nest(const char* pre, const char* a, int n, const char* mid, const char* b, const char* post) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, pre);
    for (int i = 0; i < n; i++) {
        _skcc_sb_puts(&sb, a);
    }
    _skcc_sb_puts(&sb, mid);
    for (int i = 0; i < n; i++) {
        _skcc_sb_puts(&sb, b);
    }
    _skcc_sb_puts(&sb, post);
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

TEST(parse_nesting_limit_all) {
    // every recursion and every left-deep operator chain counts a level:
    // the AST height stays below the limit, one error
    const int n = _SKCC_PARSE_MAX_DEPTH + 10;
    const char* cases[] = {
        nest("void f() { x = ", "a + ", n, "a", "", "; }"),
        nest("void f() { x = (", "a, ", n, "a", "", "); }"),
        nest("void f() { x = a", ".x", n, "", "", "; }"),
        nest("void f() { i", "++", n, "", "", "; }"),
        nest("void f() { x = a", "[0]", n, "", "", "; }"),
        nest("void f() { x = ", "abs(", n, "a", ")", "; }"),
        nest("void f() { x = ", "vec4(", n, "a", ")", "; }"),
        nest("void f() { x = ", "- ", n, "a", "", "; }"),
        nest("void f() { x = ", "a = ", n, "a", "", "; }"),
        nest("void f() { x = ", "b ? a : ", n, "a", "", "; }"),
        nest("void f() { ", "{ ", n, "", "} ", "}"),
        nest("void f() { ", "if (b) ", n, "x = 1;", "", " }"),
        nest("void f() { float a[", "float[", n, "1](1.0).length()", "", "]; }"),
        nest("struct S { ", "struct { ", n, "float x; ", "} m; ", "};"),
        nest("float a[1] = ", "{ ", n, "1.0", "} ", ";"),
    };
    for (int i = 0; i < _SKCC_COUNTOF(cases); i++) {
        parse_parse(cases[i]);
        T_EQ_INT(diag.num_errors, 1);
        T_ASSERT(_skcc_str_ends_with(parse_first_error(), _SKCC_STR("nesting too deep")));
    }
    // long chains below the limit are fine
    parse_parse(nest("void f() { x = ", "a + ", _SKCC_PARSE_MAX_DEPTH - 10, "a", "", "; }"));
    T_NO_ERRORS();
    parse_parse(nest("void f() { x = ", "abs(", _SKCC_PARSE_MAX_DEPTH / 4, "a", ")", "; }"));
    T_NO_ERRORS();
}

void suite_front_parse(void) {
    RUN(parse_binary_precedence);
    RUN(parse_unary_postfix);
    RUN(parse_ternary_assign_comma);
    RUN(parse_literals_and_calls);
    RUN(parse_constructors);
    RUN(parse_postfix_chains);
    RUN(parse_global_vars);
    RUN(parse_arrays);
    RUN(parse_structs);
    RUN(parse_interface_blocks);
    RUN(parse_defaults_and_redecls);
    RUN(parse_functions);
    RUN(parse_if_else);
    RUN(parse_loops);
    RUN(parse_switch);
    RUN(parse_jumps_and_misc_statements);
    RUN(parse_errors);
    RUN(parse_error_recovery);
    RUN(parse_nesting_limit);
    RUN(parse_nesting_limit_all);
}

// unity build: macros are local to this file
#undef T_NO_ERRORS
