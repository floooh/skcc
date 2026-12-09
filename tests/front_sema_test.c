// LLM maintained
// Semantic analysis tests: one test per rule area of
// doc/spec/03-glsl-language.md (Semantic analysis).
#include "test.h"

static _skcc_sema_t sema_sema;

// first error message, or "" when there is none
static _skcc_str_t sema_first_error(void) {
    for (int i = 0; i < diag.msgs.len; i++) {
        if (diag.msgs.items[i].kind == _SKCC_DIAG_ERROR) {
            return diag.msgs.items[i].msg;
        }
    }
    return _SKCC_STR("");
}

// lex + pp + parse + sema for a stage, returns the first error or ""
static _skcc_str_t compile(_skcc_stage_t stage, const char* src) {
    _skcc_diag_init(&diag, t_arena());
    _skcc_token_arr_t raw = { 0 };
    _skcc_token_arr_t toks = { 0 };
    _skcc_lex_run(t_arena(), &diag, _skcc_str_from_cstr(src), 0, 0, &raw);
    _skcc_pp_run(t_arena(), &diag, &raw, &toks);
    _skcc_lex_classify_keywords(&toks);
    _skcc_ast_node_t* root = _skcc_parse_run(t_arena(), &diag, &toks);
    if (diag.num_errors > 0) {
        return _skcc_str_fmt(t_arena(), "parse: %.*s", _SKCC_STR_ARG(sema_first_error()));
    }
    _skcc_sema_run(&sema_sema, t_arena(), &diag, root, stage);
    return sema_first_error();
}

static _skcc_str_t fs(const char* src) {
    return compile(_SKCC_STAGE_FS, src);
}

static _skcc_str_t vs(const char* src) {
    return compile(_SKCC_STAGE_VS, src);
}

static _skcc_str_t cs(const char* src) {
    return compile(_SKCC_STAGE_CS, src);
}

// type of the last expression statement in main(), with its folded value:
// "int = 3", "vec4", or "error: <message>"
static _skcc_str_t expr_in(_skcc_stage_t stage, const char* decls, const char* sema_expr) {
    _skcc_str_t src = _skcc_str_fmt(t_arena(), "%s\nvoid main() {\n%s;\n}\n", decls, sema_expr);
    _skcc_str_t err = compile(stage, src.ptr);
    if (err.len > 0) {
        return _skcc_str_fmt(t_arena(), "error: %.*s", _SKCC_STR_ARG(err));
    }
    const _skcc_ast_node_t* body = 0;
    for (int i = 0; i < sema_sema.root->list.len; i++) {
        const _skcc_ast_node_t* n = sema_sema.root->list.items[i];
        if ((n->kind == _SKCC_AST_FUNC) && _skcc_str_eq_cstr(n->name, "main") && n->b) {
            body = n->b;
        }
    }
    SKCC_ASSERT(body);
    const _skcc_ast_node_t* e = _skcc_arr_last(&body->list)->a;
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_types_put_name(&sb, e->ty);
    if (e->cval) {
        _skcc_sb_puts(&sb, " = ");
        _skcc_types_put_const(&sb, e->cval);
    }
    return _skcc_sb_str(&sb);
}

static _skcc_str_t sema_expr(const char* decls, const char* e) {
    return expr_in(_SKCC_STAGE_FS, decls, e);
}

// member offsets of the first block global: "a=0 b=16 ..."
static _skcc_str_t block_offsets(void) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (int i = 0; i < sema_sema.globals.len; i++) {
        const _skcc_type_t* t = sema_sema.globals.items[i]->type;
        if (t->is_block) {
            for (int m = 0; m < t->num_members; m++) {
                _skcc_sb_printf(&sb, "%s%.*s=%d", (m > 0) ? " " : "", _SKCC_STR_ARG(t->members[m].name), t->members[m].offset);
            }
            break;
        }
    }
    return _skcc_sb_str(&sb);
}

static const _skcc_sym_t* global_sym(const char* name) {
    for (int i = 0; i < sema_sema.globals.len; i++) {
        if (_skcc_str_eq_cstr(sema_sema.globals.items[i]->name, name)) {
            return sema_sema.globals.items[i];
        }
    }
    return 0;
}

static _skcc_str_t global_type(const char* name) {
    const _skcc_sym_t* sym = global_sym(name);
    return sym ? _skcc_types_name(t_arena(), sym->type) : _SKCC_STR("<none>");
}

TEST(sema_literals) {
    T_EQ_CSTR(sema_expr("", "1"), "int = 1");
    T_EQ_CSTR(sema_expr("", "1u"), "uint = 1u");
    T_EQ_CSTR(sema_expr("", "1.5"), "float = 1.5");
    T_EQ_CSTR(sema_expr("", "2.0lf"), "double = 2.0lf");
    T_EQ_CSTR(sema_expr("", "0x10"), "int = 16");
    T_EQ_CSTR(sema_expr("", "010"), "int = 8");
    T_EQ_CSTR(sema_expr("", "0xFFFFFFFF"), "int = -1");
    T_EQ_CSTR(sema_expr("", "true"), "bool = true");
    T_EQ_CSTR(sema_expr("", "0x100000000"), "error: integer literal '0x100000000' does not fit in 32 bits");
    T_EQ_CSTR(sema_expr("", "0x"), "error: hexadecimal literal '0x' has no digits");
    T_EQ_CSTR(sema_expr("", "0Xu"), "error: hexadecimal literal '0Xu' has no digits");
}

TEST(sema_operators) {
    T_EQ_CSTR(sema_expr("", "1 + 2.0"), "float = 3.0");
    T_EQ_CSTR(sema_expr("", "7 / 2"), "int = 3");
    T_EQ_CSTR(sema_expr("", "-7 % 3"), "int = -1");
    T_EQ_CSTR(sema_expr("", "1u + 1"), "uint = 2u");
    T_EQ_CSTR(sema_expr("", "1 << 3u"), "int = 8");
    T_EQ_CSTR(sema_expr("", "-8 >> 1"), "int = -4");
    T_EQ_CSTR(sema_expr("", "5 & 3"), "int = 1");
    T_EQ_CSTR(sema_expr("", "~0u"), "uint = 4294967295u");
    T_EQ_CSTR(sema_expr("", "ivec2(1) + uvec2(1)"), "uvec2 = uvec2(2u, 2u)");
    T_EQ_CSTR(sema_expr("", "vec3(1.0) * 2"), "vec3 = vec3(2.0, 2.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "-ivec2(1, 2)"), "ivec2 = ivec2(-1, -2)");
    T_EQ_CSTR(sema_expr("", "1 < 2.0"), "bool = true");
    T_EQ_CSTR(sema_expr("", "vec2(1) == vec2(1.0)"), "bool = true");
    T_EQ_CSTR(sema_expr("", "true ^^ false"), "bool = true");
    T_EQ_CSTR(sema_expr("", "!true"), "bool = false");
    T_EQ_CSTR(sema_expr("", "1 / 0"), "int = 2147483647");
    T_EQ_CSTR(sema_expr("", "true ? 1 : 2.0"), "float = 1.0");
    T_EQ_CSTR(sema_expr("float a; float b;", "a = b, 2"), "int");
    // matrices
    T_EQ_CSTR(sema_expr("", "mat2(1.0) * vec2(1, 2)"), "vec2 = vec2(1.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "vec2(1, 2) * mat2(2.0)"), "vec2 = vec2(2.0, 4.0)");
    T_EQ_CSTR(sema_expr("", "mat2(1, 2, 3, 4) * mat2(5, 6, 7, 8)"), "mat2 = mat2(23.0, 34.0, 31.0, 46.0)");
    T_EQ_CSTR(sema_expr("mat2x3 a; mat4x2 b;", "a * b"), "mat4x3");
    T_EQ_CSTR(sema_expr("mat3 m;", "m + 1.0"), "mat3");
    // int and uint scalars convert to float with a matrix (no int matrices)
    T_EQ_CSTR(sema_expr("mat4 m;", "m * 2"), "mat4");
    T_EQ_CSTR(sema_expr("mat4 m;", "2u * m"), "mat4");
    T_EQ_CSTR(sema_expr("mat4 m;", "m / 2"), "mat4");
    T_EQ_CSTR(sema_expr("mat4 m;", "m += 1"), "mat4");
    T_EQ_CSTR(sema_expr("mat2 m;", "m * ivec2(1)"), "vec2");
    T_EQ_CSTR(sema_expr("dmat2 m;", "m * 2"), "dmat2");
    T_EQ_CSTR(sema_expr("mat2 m;", "m == 1"), "error: invalid operands to '==': 'mat2' and 'int'");
    T_EQ_CSTR(sema_expr("mat2 m;", "m * true"), "error: invalid operands to '*': 'mat2' and 'bool'");
    T_EQ_CSTR(sema_expr("mat2 m; int i;", "true ? m : i"), "error: the two results of '?:' have different types: 'mat2' and 'int'");
    // errors
    T_EQ_CSTR(sema_expr("", "vec2(1) + vec3(1)"), "error: invalid operands to '+': 'vec2' and 'vec3'");
    T_EQ_CSTR(sema_expr("", "1.0 % 2.0"), "error: invalid operands to '%': 'float' and 'float'");
    T_EQ_CSTR(sema_expr("", "true + 1"), "error: invalid operands to '+': 'bool' and 'int'");
    T_EQ_CSTR(sema_expr("", "1 && true"), "error: invalid operands to '&&': 'int' and 'bool'");
    T_EQ_CSTR(sema_expr("mat2 m; vec3 v;", "m * v"), "error: invalid operands to '*': 'mat2' and 'vec3'");
    T_EQ_CSTR(sema_expr("", "1 ? 1 : 2"), "error: condition of '?:' must be a bool, not 'int'");
    T_EQ_CSTR(sema_expr("", "-true"), "error: invalid operand to '-': 'bool'");
}

TEST(sema_assignment) {
    T_EQ_CSTR(sema_expr("float f;", "f = 1"), "float");
    T_EQ_CSTR(sema_expr("vec3 v;", "v *= mat3(1.0)"), "vec3");
    T_EQ_CSTR(sema_expr("vec3 v;", "v *= 2"), "vec3");
    T_EQ_CSTR(sema_expr("int i;", "i = 1.0"), "error: can't convert 'float' to 'int' in assignment");
    T_EQ_CSTR(sema_expr("float f;", "f += vec2(1)"), "error: invalid operands to '+=': 'float' and 'vec2'");
    T_EQ_CSTR(sema_expr("int i;", "i += 1.0"), "error: invalid operands to '+=': 'int' and 'float'");
    T_EQ_CSTR(sema_expr("const int c = 1;", "c = 2"), "error: assignment: can't write to const variable 'c'");
    T_EQ_CSTR(sema_expr("in vec4 p;", "p = vec4(1)"), "error: assignment: can't write to input 'p'");
    T_EQ_CSTR(sema_expr("vec2 v;", "v.xx = vec2(1)"), "error: assignment: swizzle with repeated components is not an l-value");
    T_EQ_CSTR(sema_expr("vec2 v;", "v.yx = vec2(1)"), "vec2");
    T_EQ_CSTR(sema_expr("", "1 = 2"), "error: assignment needs an l-value");
    T_EQ_CSTR(sema_expr("int i;", "i++"), "int");
    T_EQ_CSTR(sema_expr("", "++1"), "error: '++' needs an l-value");
    T_EQ_CSTR(sema_expr("layout(binding=0) uniform U { float a; } u;", "u.a = 1.0"), "error: assignment: can't write to uniform 'u'");
    T_EQ_CSTR(sema_expr("layout(binding=0) buffer B { readonly float a; float b; } bb;", "bb.a = 1.0"), "error: assignment: member 'a' is readonly");
    T_EQ_CSTR(sema_expr("layout(binding=0) buffer B { readonly float a; float b; } bb;", "bb.b = 1.0"), "float");
    T_EQ_CSTR(sema_expr("layout(binding=0) readonly buffer B { float a; };", "a = 1.0"), "error: assignment: can't write to readonly variable 'a'");
}

TEST(sema_constructors) {
    T_EQ_CSTR(sema_expr("", "vec4(1)"), "vec4 = vec4(1.0, 1.0, 1.0, 1.0)");
    T_EQ_CSTR(sema_expr("", "vec3(vec2(1, 2), 3)"), "vec3 = vec3(1.0, 2.0, 3.0)");
    T_EQ_CSTR(sema_expr("", "vec2(vec4(1, 2, 3, 4))"), "vec2 = vec2(1.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "mat2(1, 2, 3, 4)"), "mat2 = mat2(1.0, 2.0, 3.0, 4.0)");
    T_EQ_CSTR(sema_expr("", "mat2(vec4(1, 2, 3, 4))"), "mat2 = mat2(1.0, 2.0, 3.0, 4.0)");
    T_EQ_CSTR(sema_expr("", "mat3(mat2(2.0))"), "mat3 = mat3(2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 1.0)");
    T_EQ_CSTR(sema_expr("", "mat2(mat3(5.0))"), "mat2 = mat2(5.0, 0.0, 0.0, 5.0)");
    T_EQ_CSTR(sema_expr("", "float(ivec2(3, 4))"), "float = 3.0");
    T_EQ_CSTR(sema_expr("", "bool(2)"), "bool = true");
    T_EQ_CSTR(sema_expr("", "int(2.9)"), "int = 2");
    T_EQ_CSTR(sema_expr("", "uint(-1)"), "uint = 4294967295u");
    T_EQ_CSTR(sema_expr("", "ivec2(vec2(1.5, -1.5))"), "ivec2 = ivec2(1, -1)");
    T_EQ_CSTR(sema_expr("", "float[](1, 2)"), "float[2] = float[2](1.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "float[2][2](float[2](1, 2), float[2](3, 4))"), "float[2][2] = float[2][2](float[2](1.0, 2.0), float[2](3.0, 4.0))");
    T_EQ_CSTR(sema_expr("struct S { float a; vec2 b; };", "S(1, vec2(2))"), "S = S(1.0, vec2(2.0, 2.0))");
    T_EQ_CSTR(sema_expr("float f;", "vec2(f, 1)"), "vec2");
    T_EQ_CSTR(sema_expr("", "vec3(1, 2)"), "error: not enough components for constructor 'vec3' (2 of 3)");
    T_EQ_CSTR(sema_expr("", "vec2(1, 2, 3)"), "error: too many arguments to constructor 'vec2'");
    T_EQ_CSTR(sema_expr("", "mat2(mat2(1.0), 1.0)"), "error: a matrix argument to a matrix constructor must be the only argument");
    T_EQ_CSTR(sema_expr("", "float(1, 2)"), "error: constructor 'float' takes one argument");
    T_EQ_CSTR(sema_expr("", "float[3](1, 2)"), "error: constructor 'float[3]' needs 3 arguments, not 2");
    T_EQ_CSTR(sema_expr("struct S { float a; };", "S(1, 2)"), "error: constructor 'S' needs 1 arguments, not 2");
    T_EQ_CSTR(sema_expr("struct S { int a; };", "S(1.5)"), "error: can't convert 'float' to 'int' in struct constructor");
    T_EQ_CSTR(sema_expr("", "vec2(float[2](1, 2))"), "error: constructor 'vec2' can't take 'float[2]'");
    // sampler constructors
    const char* res = "layout(binding=0) uniform texture2D t; layout(binding=1) uniform sampler s; layout(binding=2) uniform samplerShadow ss;";
    T_EQ_CSTR(sema_expr(res, "sampler2D(t, s)"), "sampler2D");
    T_EQ_CSTR(sema_expr(res, "sampler2DShadow(t, ss)"), "sampler2DShadow");
    T_EQ_CSTR(sema_expr(res, "sampler3D(t, s)"), "error: constructor 'sampler3D' needs a matching texture and a sampler");
    T_EQ_CSTR(sema_expr(res, "texture2D(t)"), "error: can't construct 'texture2D'");
}

TEST(sema_init_lists) {
    T_EQ_CSTR(fs("void main() { float a[2] = {1.0, 2}; vec2 v = {1, 2}; mat2 m = {{1, 0}, {0, 1}}; }"), "");
    T_EQ_CSTR(fs("struct S { int a; float b[2]; }; const S s = { 1, { 2.0, 3.0 } }; void main() {}"), "");
    T_EQ_CSTR(global_type("s"), "S");
    T_EQ_CSTR(fs("const float a[] = { 1.0, 2.0, 3.0 }; void main() {}"), "");
    T_EQ_CSTR(global_type("a"), "float[3]");
    T_EQ_CSTR(fs("void main() { vec2 v = {1, 2, 3}; }"), "initializer list for 'vec2' needs 2 elements, not 3");
    T_EQ_CSTR(fs("void main() { float x = {1.0}; }"), "an initializer list can't initialize 'float'");
    T_EQ_CSTR(fs("void main() { vec2 v; v = {1, 2}; }"), "parse: expected an expression but found '{'");
}

TEST(sema_access) {
    T_EQ_CSTR(sema_expr("", "vec4(1, 2, 3, 4).wzy"), "vec3 = vec3(4.0, 3.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "vec4(1, 2, 3, 4).g"), "float = 2.0");
    T_EQ_CSTR(sema_expr("float f;", "f.xxx"), "vec3");
    T_EQ_CSTR(sema_expr("vec2 v;", "v.xr"), "error: swizzle 'xr' mixes component sets");
    T_EQ_CSTR(sema_expr("vec2 v;", "v.z"), "error: swizzle 'z' is out of range for 'vec2'");
    T_EQ_CSTR(sema_expr("vec4 v;", "v.xyzwx"), "error: swizzle 'xyzwx' has more than 4 components");
    T_EQ_CSTR(sema_expr("struct S { float a; ivec2 b; }; const S s = S(1.0, ivec2(2, 3));", "s.b"), "ivec2 = ivec2(2, 3)");
    T_EQ_CSTR(sema_expr("struct S { float a; }; S s;", "s.c"), "error: 'S' has no member 'c'");
    T_EQ_CSTR(sema_expr("mat2 m;", "m.x"), "error: '.x' needs a struct or a vector, not 'mat2'");
    T_EQ_CSTR(sema_expr("const float a[3] = float[3](1.0, 2.0, 3.0);", "a[1]"), "float = 2.0");
    T_EQ_CSTR(sema_expr("float a[3];", "a[3]"), "error: index 3 is out of range (size 3)");
    T_EQ_CSTR(sema_expr("float a[3];", "a[-1]"), "error: index -1 is negative");
    T_EQ_CSTR(sema_expr("float a[3];", "a[1.0]"), "error: index must be an int or uint scalar, not 'float'");
    T_EQ_CSTR(sema_expr("", "mat3(1.0)[2]"), "vec3 = vec3(0.0, 0.0, 1.0)");
    T_EQ_CSTR(sema_expr("vec3 v; int i;", "v[i]"), "float");
    T_EQ_CSTR(sema_expr("float f;", "f[0]"), "error: '[]' needs an array, vector or matrix, not 'float'");
    T_EQ_CSTR(sema_expr("float a[3];", "a.length()"), "int = 3");
    T_EQ_CSTR(sema_expr("mat2x3 m;", "m.length()"), "int = 2");
    T_EQ_CSTR(sema_expr("layout(binding=0) buffer B { float x[]; } b;", "b.x.length()"), "int");
    T_EQ_CSTR(sema_expr("float a[3];", "a.size()"), "error: unknown method 'size' (only length() exists)");
}

TEST(sema_constants) {
    T_EQ_CSTR(sema_expr("const int N = 3 * 4;", "N + 1"), "int = 13");
    T_EQ_CSTR(sema_expr("const vec2 V = vec2(1, 2);", "V.yx * 2.0"), "vec2 = vec2(4.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "max(1.0, 2.0)"), "float = 2.0");
    T_EQ_CSTR(sema_expr("", "clamp(5, 0, 3)"), "int = 3");
    T_EQ_CSTR(sema_expr("", "dot(vec2(1, 2), vec2(3, 4))"), "float = 11.0");
    T_EQ_CSTR(sema_expr("", "sqrt(vec2(16.0, 4.0))"), "vec2 = vec2(4.0, 2.0)");
    T_EQ_CSTR(sema_expr("", "cross(vec3(1, 0, 0), vec3(0, 1, 0))"), "vec3 = vec3(0.0, 0.0, 1.0)");
    T_EQ_CSTR(sema_expr("", "mod(7.0, 4.0)"), "float = 3.0");
    // constant, but not folded
    T_EQ_CSTR(sema_expr("", "transpose(mat2(1.0))"), "mat2");
    T_EQ_CSTR(fs("const float x = sin(1.0); const mat2 m = inverse(mat2(2.0)); void main() {}"), "");
    // non-constant global const initializer
    T_EQ_CSTR(fs("float g = 1.0; const float c = g; void main() {}"), "initializer of global const 'c' must be a constant expression");
    T_EQ_CSTR(fs("void main() { float g = 1.0; const float c = g; }"), "");
    // array sizes
    T_EQ_CSTR(fs("const int N = 2; float a[N * 2]; void main() {}"), "");
    T_EQ_CSTR(global_type("a"), "float[4]");
    T_EQ_CSTR(fs("float a[0]; void main() {}"), "array size must be greater than zero");
    T_EQ_CSTR(fs("int n = 2; float a[n]; void main() {}"), "array size must be a constant integer expression");
    T_EQ_CSTR(fs("float a[2.0]; void main() {}"), "array size must be a constant integer expression");
    // specialization constants fold with the default value
    T_EQ_CSTR(fs("layout(constant_id=1) const int N = 4; float a[N + 1]; void main() {}"), "");
    T_EQ_CSTR(global_type("a"), "float[5]");
    T_EQ_CSTR(fs("layout(constant_id=1) const vec2 V = vec2(1); void main() {}"), "specialization constants must be scalars");
    T_EQ_CSTR(fs("layout(constant_id=1) const int N = 4; void main() { switch (1) { case N: break; } }"), "case label must be a constant int or uint expression");
}

// float to integer folding: NaN gives 0, out of range saturates (the
// same on every host); integer built-ins wrap around
TEST(sema_fold_float_to_int) {
    T_EQ_CSTR(sema_expr("", "int(1e30)"), "int = 2147483647");
    T_EQ_CSTR(sema_expr("", "int(-1e30)"), "int = -2147483648");
    T_EQ_CSTR(sema_expr("", "int(2147483520.0)"), "int = 2147483520");
    T_EQ_CSTR(sema_expr("", "int(-2.75)"), "int = -2");
    T_EQ_CSTR(sema_expr("", "uint(1e30)"), "uint = 4294967295u");
    T_EQ_CSTR(sema_expr("", "uint(3.5)"), "uint = 3u");
    // negative values to uint go through int (as glslang)
    T_EQ_CSTR(sema_expr("", "uint(-1.0)"), "uint = 4294967295u");
    T_EQ_CSTR(sema_expr("", "uint(-1e30)"), "uint = 2147483648u");
    T_EQ_CSTR(sema_expr("", "int(sqrt(-1.0))"), "int = 0");
    T_EQ_CSTR(sema_expr("", "uint(sqrt(-1.0))"), "uint = 0u");
    T_EQ_CSTR(sema_expr("", "ivec2(vec2(1e30, -1e30))"), "ivec2 = ivec2(2147483647, -2147483648)");
    T_EQ_CSTR(sema_expr("const float F = 1e30;", "int(F)"), "int = 2147483647");
    T_EQ_CSTR(sema_expr("", "int(3000000000u)"), "int = -1294967296");
    T_EQ_CSTR(sema_expr("", "abs(-2147483647 - 1)"), "int = -2147483648");
    T_EQ_CSTR(sema_expr("", "abs(ivec2(-2147483647 - 1, -3))"), "ivec2 = ivec2(-2147483648, 3)");
    T_EQ_CSTR(sema_expr("", "clamp(4000000000u, 1u, 4294967295u)"), "uint = 4000000000u");
    T_EQ_CSTR(fs("float a[int(1e30)]; void main() {}"), "array size 2147483647 is too large (max 4194304)");
}

TEST(sema_calls) {
    const char* fns = "float f(float x) { return x; } int f(int x) { return x; }";
    T_EQ_CSTR(sema_expr(fns, "f(1)"), "int");
    T_EQ_CSTR(sema_expr(fns, "f(1u)"), "float");
    T_EQ_CSTR(sema_expr(fns, "f(true)"), "error: no matching overload for 'f(bool)'");
    T_EQ_CSTR(sema_expr("void g(float a, int b) {} void g(int a, float b) {}", "g(1, 1)"), "error: ambiguous call to 'g(int, int)'");
    // int to float is better than int to double
    T_EQ_CSTR(sema_expr("double h(double x) { return x; } float h(float x) { return x; }", "h(1)"), "float");
    // float to double is better than any other conversion
    T_EQ_CSTR(sema_expr("double h(double x) { return x; } int h(uint x) { return 0; }", "h(1.0)"), "double");
    // exact uint beats a conversion, int to uint and int to float are equal
    T_EQ_CSTR(sema_expr("", "min(1u, 2)"), "uint = 1u");
    T_EQ_CSTR(sema_expr("", "foo(1)"), "error: no function 'foo'");
    T_EQ_CSTR(sema_expr("float k;", "k(1)"), "error: 'k' is not a function");
    T_EQ_CSTR(sema_expr("void f() {}", "f"), "error: 'f' is a function, not a variable");
    T_EQ_CSTR(sema_expr("void f(out float x) { x = 1.0; }", "f(2.0)"), "error: out argument needs an l-value");
    T_EQ_CSTR(sema_expr("void f(out float x) { x = 1.0; } int i;", "f(i)"), "error: no matching overload for 'f(int)'");
    T_EQ_CSTR(sema_expr("void f(out int x) { x = 1; } float v;", "f(v)"), "void");
    T_EQ_CSTR(sema_expr("void f(inout float x) {} int i;", "f(i)"), "error: no matching overload for 'f(int)'");
    T_EQ_CSTR(sema_expr("float m;", "modf(1.5, m)"), "float");
    T_EQ_CSTR(sema_expr("", "modf(1.0, 2.0)"), "error: out argument needs an l-value");
    T_EQ_CSTR(sema_expr("void f() {}", "f() + 1"), "error: invalid operands to '+': 'void' and 'int'");
    T_EQ_CSTR(sema_expr("void f(float x) {}", "f(f(1.0))"), "error: void value as function argument");
    // opaque arguments of user functions
    const char* ts = "layout(binding=0) uniform texture2D t; layout(binding=0) uniform sampler s;"
                     " layout(binding=1) uniform sampler2D c; void f(sampler2D x) {}";
    T_EQ_CSTR(sema_expr(ts, "f(c)"), "void");
    T_EQ_CSTR(sema_expr(ts, "f(sampler2D(t, s))"), "error: sampler constructor must appear at point of use");
    const char* imgs = "layout(binding=0, r32f) uniform image2D a; layout(binding=1) uniform writeonly image2D b[2];"
                       " void f(writeonly image2D x) {}";
    T_EQ_CSTR(sema_expr(imgs, "f(b[1])"), "void");
    T_EQ_CSTR(sema_expr(imgs, "f(a)"), "error: image with a format qualifier can't be a function argument");
    const char* arrs = "layout(binding=0, r32f) uniform image2D a[2]; layout(binding=2) uniform writeonly image2D b[2];"
                       " void f(writeonly image2D x[2]) {}";
    T_EQ_CSTR(sema_expr(arrs, "f(b)"), "void");
    T_EQ_CSTR(sema_expr(arrs, "f(a)"), "error: image with a format qualifier can't be a function argument");
}

TEST(sema_builtin_calls) {
    const char* res = "layout(binding=0) uniform sampler2D tex; layout(binding=1) uniform texture2D t; layout(binding=2) uniform sampler s; ivec2 o;";
    T_EQ_CSTR(sema_expr(res, "texture(tex, vec2(0))"), "vec4");
    T_EQ_CSTR(sema_expr(res, "texture(sampler2D(t, s), vec2(0), 1.0)"), "vec4");
    T_EQ_CSTR(sema_expr(res, "texture(tex, vec3(0))"), "error: no matching overload for 'texture(sampler2D, vec3)'");
    T_EQ_CSTR(sema_expr(res, "texture(t, vec2(0))"), "error: no matching overload for 'texture(texture2D, vec2)'");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_VS, res, "texture(tex, vec2(0), 1.0)"), "error: 'texture(sampler2D, vec2, float)' is not available in vertex shaders");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_VS, res, "textureLod(tex, vec2(0), 1.0)"), "vec4");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_VS, "float x;", "dFdx(x)"), "error: 'dFdx(float)' is not available in vertex shaders");
    T_EQ_CSTR(sema_expr(res, "textureOffset(tex, vec2(0), ivec2(1))"), "vec4");
    T_EQ_CSTR(sema_expr(res, "textureOffset(tex, vec2(0), o)"), "error: argument 3 of 'textureOffset' must be a constant expression");
    T_EQ_CSTR(sema_expr(res, "textureGather(tex, vec2(0), 4)"), "error: component argument of 'textureGather' must be 0, 1, 2 or 3");
    T_EQ_CSTR(sema_expr(res, "textureSize(tex, 0)"), "ivec2");
    T_EQ_CSTR(sema_expr("layout(binding=0, rgba8) uniform image2D img;", "imageLoad(img, ivec2(0))"), "vec4");
    T_EQ_CSTR(sema_expr("layout(binding=0, r32ui) uniform uimage2D img;", "imageAtomicAdd(img, ivec2(0), 1u)"), "uint");
    T_EQ_CSTR(sema_expr("layout(binding=0, r32ui) uniform uimage2D img;", "imageAtomicAdd(img, ivec2(0), 1)"), "uint");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_CS, "shared uint s;", "atomicAdd(s, 1u)"), "uint");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_CS, "layout(binding=0) buffer B { int v[]; } b;", "atomicMax(b.v[2], 1)"), "int");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_CS, "uint g;", "atomicAdd(g, 1u)"), "error: first argument of 'atomicAdd' must be a buffer or shared variable");
    T_EQ_CSTR(sema_expr("in vec4 c;", "interpolateAtCentroid(c)"), "vec4");
    T_EQ_CSTR(sema_expr("vec4 c;", "interpolateAtSample(c, 0)"), "error: first argument of 'interpolateAtSample' must be a fragment shader input");
    T_EQ_CSTR(expr_in(_SKCC_STAGE_CS, "", "barrier()"), "void");
    T_EQ_CSTR(sema_expr("layout(input_attachment_index=0, binding=0) uniform subpassInput sp;", "subpassLoad(sp)"), "vec4");
}

TEST(sema_declarations) {
    T_EQ_CSTR(fs("void main() { int a; int a; }"), "redefinition of 'a'");
    T_EQ_CSTR(fs("void main() { { int a; } { int a; } int a; }"), "");
    T_EQ_CSTR(fs("void main() { for (int i = 0; i < 2; i++) { int i; } }"), "redefinition of 'i'");
    T_EQ_CSTR(fs("void main() { while (true) { int x; } int x; }"), "");
    T_EQ_CSTR(fs("float x; void x() {} void main() {}"), "redefinition of 'x'");
    T_EQ_CSTR(fs("void main() { float x = 1.0; { int x = 2; } }"), "");
    T_EQ_CSTR(fs("struct S { float a; }; void main() { float S = 1.0; }"), "");
    T_EQ_CSTR(fs("void main() { const int a; }"), "const variable 'a' needs an initializer");
    T_EQ_CSTR(fs("void main() { void v; }"), "variable 'v' can't be void");
    T_EQ_CSTR(fs("void main() { float a[]; }"), "array 'a' has no size (declare a size or use constant indices)");
    T_EQ_CSTR(fs("void main() { int64_t a; }"), "64-bit integer types need GL_ARB_gpu_shader_int64, which is not supported");
    T_EQ_CSTR(fs("float gl_x; void main() {}"), "identifiers starting with 'gl_' are reserved ('gl_x')");
    T_EQ_CSTR(fs("void main() { sampler2D s; }"), "opaque type 'sampler2D' can only be used for uniforms and function parameters");
    T_EQ_CSTR(fs("void main() { uniform float x; }"), "qualifier 'uniform' can't be used on local variables");
    T_EQ_CSTR(fs("const in float x; void main() {}"), "only one storage qualifier is allowed");
    T_EQ_CSTR(fs("inout float x; void main() {}"), "qualifier 'inout' can't be used on global variables");
    T_EQ_CSTR(fs("uniform float x; void main() {}"), "non-opaque uniforms outside a block are not allowed in Vulkan GLSL ('x')");
    T_EQ_CSTR(fs("buffer float x; void main() {}"), "'buffer' can only be used on interface blocks");
    T_EQ_CSTR(fs("readonly float x; void main() {}"), "memory qualifiers can only be used on images and buffer blocks");
    T_EQ_CSTR(fs("precision highp float; precision mediump sampler2D; void main() {}"), "");
    T_EQ_CSTR(fs("precision highp vec4; void main() {}"), "precision can only be set for float, int and opaque types");
    // structs
    T_EQ_CSTR(fs("struct S { float a; float a; }; void main() {}"), "duplicate member 'a'");
    T_EQ_CSTR(fs("struct S { sampler2D s; }; void main() {}"), "opaque types in structs are not supported ('s')");
    T_EQ_CSTR(fs("struct S { struct T { float a; } t; }; void main() {}"), "embedded struct definitions are not supported");
    T_EQ_CSTR(fs("struct S { float a[]; }; void main() {}"), "struct member 'a' must have a size");
    T_EQ_CSTR(fs("struct { float a; } s1, s2; void main() { s1 = s2; }"), "");
    // implicitly sized arrays
    T_EQ_CSTR(fs("float a[]; void main() { a[3] = 1.0; }"), "");
    T_EQ_CSTR(global_type("a"), "float[4]");
    T_EQ_CSTR(fs("float a[]; void main() { int i = 0; a[i] = 1.0; }"), "an implicitly sized array can only be indexed with a constant");
    T_EQ_CSTR(fs("float a[]; float a[5]; void main() { a[4] = 1.0; }"), "");
    T_EQ_CSTR(global_type("a"), "float[5]");
    T_EQ_CSTR(fs("float a[]; void main() {}"), "array 'a' has no size (declare a size or use constant indices)");
}

TEST(sema_functions) {
    T_EQ_CSTR(fs("int f(); void main() { f(); }"), "function 'f' is called but not defined");
    T_EQ_CSTR(fs("void f(); void main() {}"), "");
    T_EQ_CSTR(fs("int f(int); void main() { f(1); } int f(int x) { return x; }"), "");
    T_EQ_CSTR(fs("void main() {} void main() {}"), "redefinition of function 'main'");
    // functions called by global initializers count as calls from main
    T_EQ_CSTR(fs("float h(); float g = h(); void main() {}"), "function 'h' is called but not defined");
    T_EQ_CSTR(fs("float h() { return 1.0; } float g = h(); void main() {}"), "");
    T_ASSERT((sema_sema.main->fn.calls.len == 1) && _skcc_str_eq_cstr(sema_sema.main->fn.calls.items[0]->name, "h"));
    T_EQ_CSTR(fs("float h(); float g = h(); void main() {} float h() { return g; }"), "");
    T_EQ_CSTR(fs("int f(int x) { return g(x); } void main() {}"), "no function 'g'");
    T_EQ_CSTR(fs("int g(int x); int f(int x) { return g(x); } int g(int x) { return f(x); } void main() { f(1); }"),
        "function 'g' is recursive (recursion is not allowed)");
    T_EQ_CSTR(fs("void foo() {}"), "missing 'void main()' function");
    T_EQ_CSTR(fs("int main() { return 0; }"), "'main' must be declared as 'void main()'");
    T_EQ_CSTR(fs("float f() { return 1.0; } int f() { return 1; } void main() {}"), "function 'f' differs from an earlier declaration only in the return type");
    T_EQ_CSTR(fs("void f(in float x); void f(out float x) {} void main() {}"), "parameter qualifiers of 'f' differ from an earlier declaration");
    T_EQ_CSTR(fs("float sin(float x) { return x; } void main() {}"), "built-in function 'sin' can't be redeclared");
    T_EQ_CSTR(fs("float sin(int x) { return 1.0; } void main() { sin(1); sin(1.0); }"), "");
    T_EQ_CSTR(fs("float f() { return; } void main() {}"), "function 'f' must return a value");
    T_EQ_CSTR(fs("void f() { return 1; } void main() {}"), "void function 'f' can't return a value");
    T_EQ_CSTR(fs("int f() { return 1.0; } void main() {}"), "can't convert 'float' to 'int' in return");
    T_EQ_CSTR(fs("float f(float x) { float x; return x; } void main() {}"), "redefinition of 'x'");
    T_EQ_CSTR(fs("void f(out sampler2D s) {} void main() {}"), "opaque parameters can only be 'in'");
    T_EQ_CSTR(fs("void f(const out float x) {} void main() {}"), "'const' parameters can't be out or inout");
    T_EQ_CSTR(fs("void f(float a[]) {} void main() {}"), "array parameters need a size");
    T_EQ_CSTR(fs("void f(const float x) { x = 1.0; } void main() {}"), "assignment: can't write to const parameter 'x'");
    T_EQ_CSTR(fs("sampler2D f() {} void main() {}"), "functions can't return 'sampler2D'");
    T_EQ_CSTR(fs("float[2] f() { return float[2](1.0, 2.0); } void main() { float a[2] = f(); }"), "");
}

TEST(sema_statements) {
    T_EQ_CSTR(fs("void main() { break; }"), "'break' outside of a loop or switch");
    T_EQ_CSTR(fs("void main() { continue; }"), "'continue' outside of a loop");
    T_EQ_CSTR(fs("void main() { switch (1) { case 0: continue; } }"), "'continue' outside of a loop");
    T_EQ_CSTR(fs("void main() { for (;;) { switch (1) { case 0: continue; } } }"), "");
    T_EQ_CSTR(vs("void main() { discard; }"), "'discard' is only allowed in fragment shaders");
    T_EQ_CSTR(fs("void main() { if (1) {} }"), "if condition must be a bool, not 'int'");
    T_EQ_CSTR(fs("void main() { while (1.0) {} }"), "while condition must be a bool, not 'float'");
    T_EQ_CSTR(fs("bool f() { return true; } void main() { while (bool b = f()) {} for (int i = 0; bool c = i < 2; i++) {} }"), "");
    T_EQ_CSTR(fs("void main() { do {} while (2); }"), "do-while condition must be a bool, not 'int'");
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { case 1: break; case 1: break; } }"), "duplicate case label");
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { x = 2; case 1: break; } }"), "statement before the first case label of a switch");
    T_EQ_CSTR(fs("void main() { switch (1.0) { default: break; } }"), "switch expression must be an int or uint scalar, not 'float'");
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { case 1: } }"), "the last case label of a switch needs a statement");
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { default: break; default: break; } }"), "more than one default label in a switch");
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { case x: break; } }"), "case label must be a constant int or uint expression");
    // built-ins that are not folded: constant without a value
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { case floatBitsToInt(1.0): break; } }"), "case label must be a constant int or uint expression");
    T_EQ_CSTR(fs("void main() { int x = 1; switch (x) { case int(determinant(mat2(1.0))): break; } }"), "case label must be a constant int or uint expression");
    T_EQ_CSTR(fs("void main() { uint x = 1u; switch (x) { case 1: break; case 2u: { int y; } } }"), "");
    T_EQ_CSTR(fs("void main() { case 1: ; }"), "case label outside of a switch");
}

TEST(sema_stage_io) {
    T_EQ_CSTR(vs("in vec4 pos; in ivec2 idx; out vec2 uv; flat out int id; void main() { gl_Position = pos; }"), "");
    T_EQ_CSTR(fs("in int i; out vec4 c; void main() {}"), "fragment shader inputs with integer or double types must be 'flat'");
    T_EQ_CSTR(fs("flat in int i; out vec4 c; void main() {}"), "");
    T_EQ_CSTR(fs("out bool b; void main() {}"), "in/out variables can't have bool types");
    T_EQ_CSTR(fs("out mat4 m; void main() {}"), "fragment shader outputs must be float, int or uint scalars or vectors (or arrays of them), not 'mat4'");
    T_EQ_CSTR(vs("flat in vec4 a; void main() {}"), "qualifier 'flat' can't be used on vertex shader inputs");
    T_EQ_CSTR(vs("struct S { float a; }; in S s; void main() {}"), "vertex shader inputs can't be structs");
    T_EQ_CSTR(vs("struct S { float a; }; out S s; void main() {}"), "");
    T_EQ_CSTR(fs("shared float s; void main() {}"), "'shared' variables are only allowed in compute shaders");
    T_EQ_CSTR(cs("in vec4 a; void main() {}"), "compute shaders have no user in/out variables");
    T_EQ_CSTR(vs("flat smooth out vec4 a; void main() {}"), "only one interpolation qualifier (flat, smooth, noperspective) is allowed");
    T_EQ_CSTR(vs("in vec4 a = vec4(1); void main() {}"), "in variables can't have initializers");
    T_EQ_CSTR(vs("invariant in vec4 a; void main() {}"), "qualifier 'invariant' can't be used on vertex shader inputs");
    T_EQ_CSTR(vs("out vec4 a; invariant a; invariant gl_Position; void main() {}"), "");
    T_EQ_CSTR(fs("in vec4 a; invariant a; void main() {}"), "'invariant' can only be used on outputs");
    // invariant fragment shader outputs (as glslang)
    T_EQ_CSTR(fs("layout(location=0) invariant out vec4 c; void main() { c = vec4(1); }"), "");
    T_EQ_CSTR(fs("layout(location=0) flat invariant out vec4 c; void main() { c = vec4(1); }"), "qualifier 'flat' can't be used on fragment shader outputs");
    // precision qualifiers only on float, int, uint and opaque types (as glslang)
    T_EQ_CSTR(fs("struct S { highp vec4 v; lowp ivec2 i[2]; }; layout(binding=0) uniform mediump texture2D t; highp float f(highp uvec2 u) { return 1.0; } void main() { highp mat4 m; }"), "");
    T_EQ_CSTR(fs("void main() { highp bool b = true; }"), "type 'bool' can't have a precision qualifier");
    T_EQ_CSTR(fs("struct S { float x; }; void main() { highp S s; }"), "type 'S' can't have a precision qualifier");
    T_EQ_CSTR(fs("void main() { mediump double d[2]; }"), "type 'double[2]' can't have a precision qualifier");
    T_EQ_CSTR(fs("void f(lowp dvec2 d) {} void main() {}"), "type 'dvec2' can't have a precision qualifier");
    T_EQ_CSTR(fs("highp bvec2 f() { return bvec2(true); } void main() {}"), "type 'bvec2' can't have a precision qualifier");
    T_EQ_CSTR(fs("struct S { highp bool b; }; void main() {}"), "type 'bool' can't have a precision qualifier");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { highp bool b; }; void main() {}"), "type 'bool' can't have a precision qualifier");
    T_EQ_CSTR(fs("void main() { gl_Position = vec4(0); }"), "undeclared identifier 'gl_Position'");
    T_EQ_CSTR(vs("void main() { gl_VertexIndex = 1; }"), "assignment: can't write to input 'gl_VertexIndex'");
    T_EQ_CSTR(fs("void main() { gl_FragDepth = gl_FragCoord.z; gl_SampleMask[0] = 1; }"), "");
    // built-in redeclarations
    T_EQ_CSTR(vs("out float gl_ClipDistance[2]; void main() { gl_ClipDistance[1] = 0.0; }"), "");
    T_EQ_CSTR(vs("out float gl_ClipDistance[2]; void main() { gl_ClipDistance[2] = 0.0; }"), "index 2 is out of range (size 2)");
    T_EQ_CSTR(vs("void main() { gl_ClipDistance[3] = 0.0; }"), "");
    T_EQ_CSTR(global_type("gl_ClipDistance"), "float[4]");
    T_EQ_CSTR(vs("out gl_PerVertex { vec4 gl_Position; }; void main() { gl_Position = vec4(1); }"), "");
    T_EQ_CSTR(fs("layout(depth_greater) out float gl_FragDepth; void main() {}"), "");
    T_ASSERT(sema_sema.modes.depth_layout == _SKCC_DEPTH_LAYOUT_GREATER);
    T_EQ_CSTR(vs("out vec4 gl_Foo; void main() {}"), "identifiers starting with 'gl_' are reserved ('gl_Foo')");
    T_EQ_CSTR(vs("in int gl_VertexIndex; void main() {}"), "invalid redeclaration of built-in 'gl_VertexIndex'");
    // no initializer on a redeclaration
    T_EQ_CSTR(fs("layout(depth_any) out float gl_FragDepth = 0.5; void main() {}"), "invalid redeclaration of built-in 'gl_FragDepth'");
    T_EQ_CSTR(fs("in vec4 gl_FragCoord = vec4(0.0); void main() {}"), "invalid redeclaration of built-in 'gl_FragCoord'");
    T_EQ_CSTR(vs("out vec4 gl_Position = vec4(0.0); void main() {}"), "invalid redeclaration of built-in 'gl_Position'");
    // io blocks
    T_EQ_CSTR(vs("out V { vec2 uv; flat int id; } v; void main() {}"), "");
    T_EQ_CSTR(fs("in V { vec2 uv; flat int id; } v; out vec4 c; void main() { c = vec4(v.uv, 0, 1); }"), "");
    T_EQ_CSTR(vs("in V { vec2 uv; } v; void main() {}"), "in blocks are not allowed in vertex shaders");
    T_EQ_CSTR(fs("in V { int id; } v; void main() {}"), "fragment shader inputs with integer or double types must be 'flat'");
}

TEST(sema_blocks) {
    T_EQ_CSTR(fs("layout(binding=0, std140) uniform U { float a; vec3 b; float c[2]; mat4 d; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "a=0 b=16 c=32 d=64");
    T_EQ_CSTR(fs("layout(binding=0, std430) buffer B { float a; vec3 b; float c[2]; mat4 d; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "a=0 b=16 c=28 d=48");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { layout(offset=32) float a; float b; layout(offset=0) vec4 c; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "a=32 b=36 c=0");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { layout(offset=2) float a; }; void main() {}"), "offset 2 of member 'a' is not a multiple of its alignment 4");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { vec4 a; layout(offset=8) float b; }; void main() {}"), "member 'b' at offset 8 overlaps member 'a'");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { layout(align=32) float a; float b; layout(align=64) float c; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "a=0 b=4 c=64");
    T_EQ_CSTR(fs("layout(binding=0, row_major) uniform U { mat2x3 m; layout(column_major) mat2x3 n; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "m=0 n=48");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { float a[]; }; void main() {}"), "only the last member of a buffer block can be an unsized array");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { float a[]; float b; }; void main() {}"), "only the last member of a buffer block can be an unsized array");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { float b; float a[]; }; void main() { float n = float(a.length()); }"), "");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { float a; } u; layout(binding=1) uniform U { float a; } v; void main() {}"), "redefinition of block 'U'");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { float a; }; layout(binding=1) uniform V { float a; }; void main() {}"), "redefinition of 'a'");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { sampler2D s; }; void main() {}"), "block member 's' can't have type 'sampler2D'");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { float a; } u[2]; void main() { float x = u[1].a; }"), "");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { float a; } u[]; void main() {}"), "block arrays need a size");
    T_EQ_CSTR(fs("layout(binding=0, std430) uniform U { float a; }; void main() {}"), "std430 can't be used on uniform blocks (only on buffer and push_constant blocks)");
    T_EQ_CSTR(fs("layout(push_constant) uniform P { float a; vec3 b; } p; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "a=0 b=16");
    T_EQ_CSTR(fs("layout(push_constant) uniform P { float a; } p; layout(push_constant) uniform Q { float a; } q; void main() {}"), "only one push_constant block is allowed");
    T_EQ_CSTR(fs("layout(push_constant, binding=0) uniform P { float a; } p; void main() {}"), "push_constant blocks can't have a binding or set");
    T_EQ_CSTR(fs("shared U { float a; }; void main() {}"), "block 'U' needs one of the storage qualifiers uniform, buffer, in or out");
    T_EQ_CSTR(fs("layout(binding=0) uniform U { in float a; }; void main() {}"), "block member 'a' has another storage qualifier than its block");
    // defaults
    T_EQ_CSTR(fs("layout(row_major) uniform; layout(binding=0) uniform U { mat2x3 m; float x; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "m=0 x=48");
    T_EQ_CSTR(fs("layout(std430) buffer; layout(binding=0) buffer B { float a[2]; float b; }; void main() {}"), "");
    T_EQ_CSTR(block_offsets(), "a=0 b=8");
    T_EQ_CSTR(fs("layout(std430) uniform; void main() {}"), "std430 can't be the default for uniform blocks");
}

TEST(sema_layouts) {
    T_EQ_CSTR(fs("layout(location=0) uniform sampler2D t; void main() {}"), "layout qualifier 'location' can't be used on uniform variables");
    T_EQ_CSTR(vs("layout(foo) in vec4 a; void main() {}"), "unknown layout qualifier 'foo'");
    T_EQ_CSTR(fs("layout(binding) uniform sampler2D t; void main() {}"), "layout qualifier 'binding' needs a value");
    T_EQ_CSTR(fs("layout(std140=1) uniform; void main() {}"), "layout qualifier 'std140' doesn't take a value");
    T_EQ_CSTR(vs("layout(std140) in vec4 a; void main() {}"), "layout qualifier 'std140' can't be used on vertex shader inputs");
    T_EQ_CSTR(vs("int n = 1; layout(location=n) in vec4 a; void main() {}"), "value of layout qualifier 'location' must be a constant integer");
    T_EQ_CSTR(vs("layout(location=-1) in vec4 a; void main() {}"), "value of layout qualifier 'location' can't be negative");
    T_EQ_CSTR(vs("const int L = 3; layout(LOCATION=L+1) in vec4 a; void main() {}"), "");
    T_EQ_INT(global_sym("a")->layout.location, 4);
    T_EQ_CSTR(fs("layout(binding=3, set=1) uniform sampler2D t; void main() {}"), "");
    T_ASSERT((global_sym("t")->layout.binding == 3) && (global_sym("t")->layout.set == 1));
    T_EQ_CSTR(fs("layout(location=0, index=1) out vec4 c; void main() {}"), "");
    T_EQ_CSTR(vs("layout(location=0, index=1) out vec4 c; void main() {}"), "layout qualifier 'index' can't be used on vertex shader outputs");
    // component and index need a location in the same layout (as glslang)
    T_EQ_CSTR(fs("layout(index=1) out vec4 c; void main() {}"), "layout qualifier 'index' needs 'location'");
    T_EQ_CSTR(vs("layout(component=1) out vec2 a; void main() {}"), "layout qualifier 'component' needs 'location'");
    T_EQ_CSTR(vs("layout(location=0) out B { layout(component=1) vec2 a; } b; void main() {}"), "layout qualifier 'component' needs 'location'");
    T_EQ_CSTR(vs("layout(location=0, component=2) out vec2 a; void main() {}"), "");
    // images
    T_EQ_CSTR(cs("layout(binding=0, rgba8) writeonly uniform image2D img; layout(binding=1, r32i) uniform iimage2D a; void main() {}"), "");
    T_EQ_CSTR(cs("layout(binding=0, rgba8i) uniform image2D img; void main() {}"), "image format 'rgba8i' does not match 'image2D'");
    T_EQ_CSTR(cs("layout(binding=0, rgba8) uniform sampler2D img; void main() {}"), "image format 'rgba8' needs an image variable");
    T_EQ_CSTR(cs("layout(binding=0) writeonly uniform sampler2D img; void main() {}"), "memory qualifiers can only be used on images and buffer blocks");
    // subpass inputs
    T_EQ_CSTR(fs("layout(binding=0) uniform subpassInput s; void main() {}"), "subpass input 's' needs layout(input_attachment_index=N)");
    T_EQ_CSTR(vs("layout(input_attachment_index=0, binding=0) uniform subpassInput s; void main() {}"), "subpass inputs are only allowed in fragment shaders");
    T_EQ_CSTR(fs("layout(input_attachment_index=0, binding=0) uniform sampler2D s; void main() {}"), "input_attachment_index can only be used on subpass inputs");
    // layout defaults
    T_EQ_CSTR(fs("layout(early_fragment_tests) in; void main() {}"), "");
    T_ASSERT(sema_sema.modes.early_fragment_tests);
    T_EQ_CSTR(vs("layout(early_fragment_tests) in; void main() {}"), "invalid layout default declaration for vertex shaders");
    T_EQ_CSTR(fs("layout(local_size_x=1) in; void main() {}"), "layout qualifier 'local_size_x' can't be used on fragment shader 'in' defaults");
}

TEST(sema_compute) {
    T_EQ_CSTR(cs("layout(local_size_x=8, local_size_y=4) in; shared float s[gl_WorkGroupSize.x]; void main() { uvec3 n = gl_WorkGroupSize; }"), "");
    T_EQ_INT(sema_sema.modes.local_size[0], 8);
    T_EQ_INT(sema_sema.modes.local_size[1], 4);
    T_EQ_INT(sema_sema.modes.local_size[2], 1);
    T_EQ_CSTR(global_type("s"), "float[8]");
    T_EQ_CSTR(cs("void main() { uvec3 n = gl_WorkGroupSize; }"), "gl_WorkGroupSize can't be used before the work group size is declared");
    T_EQ_CSTR(cs("layout(local_size_x=0) in; void main() {}"), "local_size_x must be in the range 1..1024");
    T_EQ_CSTR(cs("layout(local_size_z=65) in; void main() {}"), "local_size_z must be in the range 1..64");
    T_EQ_CSTR(cs("layout(local_size_x=2) in; layout(local_size_x=4) in; void main() {}"), "local_size_x differs from an earlier declaration");
    T_EQ_CSTR(cs("layout(local_size_x_id=3) in; layout(local_size_x=16) in; void main() {}"), "");
    T_EQ_INT(sema_sema.modes.local_size_id[0], 3);
    T_EQ_INT(sema_sema.modes.local_size[0], 16);
    T_EQ_CSTR(cs("layout(local_size_x=4) in; void main() { gl_GlobalInvocationID.x; gl_LocalInvocationIndex; barrier(); memoryBarrierShared(); }"), "");
    T_EQ_CSTR(fs("void main() { barrier(); }"), "'barrier()' is not available in fragment shaders");
    T_EQ_CSTR(sema_expr("", "gl_MaxDrawBuffers"), "int = 32");
}

// n nested structs S0..S(n-1), each with a member of the one before
static const char* sema_struct_chain(int n) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "struct S0 { float x; };\n");
    for (int i = 1; i < n; i++) {
        _skcc_sb_printf(&sb, "struct S%d { S%d m; };\n", i, i - 1);
    }
    _skcc_sb_printf(&sb, "S%d s; void main() {}\n", n - 1);
    return _skcc_str_cstr(t_arena(), _skcc_sb_str(&sb));
}

TEST(sema_limits) {
    // array sizes
    T_EQ_CSTR(fs("void main() { float a[0x80000000u]; a[0] = 1.0; }"), "array size 2147483648 is too large (max 4194304)");
    T_EQ_CSTR(fs("float a[0x7FFFFFFF]; void main() {}"), "array size 2147483647 is too large (max 4194304)");
    T_EQ_CSTR(fs("float a[4194304]; void main() {}"), "");
    T_EQ_CSTR(fs("vec4 a[1048577]; void main() {}"), "array of 'vec4' with size 1048577 is too large (more than 4194304 scalars)");
    T_EQ_CSTR(fs("float a[2048][2049]; void main() {}"), "array of 'float[2049]' with size 2048 is too large (more than 4194304 scalars)");
    T_EQ_CSTR(fs("struct S { vec4 a[1048576]; float b; }; void main() {}"), "type 'S' is too large (more than 4194304 scalars)");
    T_EQ_CSTR(fs("struct S { vec4 a[1048576]; float b; }; S s; void main() { s.b = 1.0; }"), "type 'S' is too large (more than 4194304 scalars)");
    T_EQ_INT(diag.num_errors, 1);
    // arrays of void
    T_EQ_CSTR(fs("void a[2]; void main() {}"), "array elements can't be void");
    T_EQ_CSTR(fs("layout(binding=0) uniform B { void x[2]; vec4 y; }; void main() {}"), "array elements can't be void");
    T_EQ_CSTR(fs("void main() { int n = void[2](1, 2).length(); }"), "array elements can't be void");
    // implicitly sized arrays
    T_EQ_CSTR(fs("float g[]; void main() { float x = g[2147483647]; }"), "index 2147483647 of an implicitly sized array is too large (max 4194303)");
    T_EQ_CSTR(fs("float g[]; void main() { float x = g[0xFFFFFFFFu]; }"), "index 4294967295 of an implicitly sized array is too large (max 4194303)");
    T_EQ_CSTR(fs("float g[]; void main() { float x = g[4194303]; }"), "");
    T_EQ_CSTR(global_type("g"), "float[4194304]");
    T_EQ_CSTR(fs("vec4 g[]; void main() { vec4 x = g[1048576]; }"), "array of 'vec4' with size 1048577 is too large (more than 4194304 scalars)");
    // block size
    T_EQ_CSTR(fs("layout(binding=0) uniform B { vec4 a[0x7FFFFFF]; vec4 b; }; void main() {}"), "array size 134217727 is too large (max 4194304)");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { layout(offset=268435440) vec4 a; }; void main() {}"), "");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { layout(offset=268435440) vec4 a; vec4 b; }; void main() {}"), "block 'B' is too large (more than 268435456 bytes)");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { layout(offset=268435456) float a; }; void main() {}"), "block 'B' is too large (more than 268435456 bytes)");
    T_EQ_CSTR(fs("layout(binding=0) buffer B { layout(align=268435456) float a; layout(align=268435456) float b; }; void main() {}"), "block 'B' is too large (more than 268435456 bytes)");
    // layout values
    T_EQ_CSTR(fs("layout(binding=0x80000000u) uniform B { vec4 x; }; void main() {}"), "value of layout qualifier 'binding' is too large (max 65534)");
    T_EQ_CSTR(fs("layout(binding=0, set=63) uniform B { vec4 x; }; void main() {}"), "value of layout qualifier 'set' is too large (max 62)");
    T_EQ_CSTR(vs("layout(location=0xFFFFFFFFu) out vec4 o; void main() {}"), "value of layout qualifier 'location' is too large (max 4094)");
    T_EQ_CSTR(vs("layout(location=2147483647) out vec4 o[2]; void main() {}"), "value of layout qualifier 'location' is too large (max 4094)");
    T_EQ_CSTR(vs("layout(location=4094) out vec4 o[2]; void main() {}"), "");
    T_EQ_CSTR(fs("layout(binding=0) uniform B { layout(offset=2147483632) vec4 x; }; void main() {}"), "value of layout qualifier 'offset' is too large (max 268435456)");
    T_EQ_CSTR(cs("layout(local_size_x=1) in; layout(constant_id=0xFFFFFFFFu) const int N = 2; void main() {}"), "value of layout qualifier 'constant_id' is too large (max 2046)");
    T_EQ_CSTR(cs("layout(local_size_x_id=0xFFFFFFFFu) in; void main() {}"), "value of layout qualifier 'local_size_x_id' is too large (max 2046)");
    T_EQ_CSTR(cs("layout(local_size_x=0x80000000u) in; void main() {}"), "value of layout qualifier 'local_size_x' is too large (max 2147483647)");
    // type nesting
    T_EQ_CSTR(fs(sema_struct_chain(_SKCC_SEMA_MAX_TYPE_DEPTH)), "");
    T_EQ_CSTR(fs(sema_struct_chain(_SKCC_SEMA_MAX_TYPE_DEPTH + 10)), "type nesting too deep (more than 64 levels of arrays and structs)");
    T_EQ_INT(diag.num_errors, 1);
    // no limit for the overloads of a function
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    for (int i = 1; i <= 80; i++) {
        _skcc_sb_printf(&sb, "int f(float a[%d]) { return %d; }\n", i, i);
    }
    _skcc_sb_puts(&sb, "int f(float a[80]);\nvoid main() { float x[80]; int r = f(x); }\n");
    T_EQ_CSTR(fs(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb))), "");
    _skcc_sb_puts(&sb, "int f(float a[80]) { return 0; }\n");
    T_EQ_CSTR(fs(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb))), "redefinition of function 'f'");
}

TEST(sema_memory_qualifiers) {
    // reads of writeonly buffer memory
    const char* wb = "layout(local_size_x=1) in; layout(binding=0) writeonly buffer B { float d[]; };\n";
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { d[0] = 1.0; uint n = uint(d.length()); }", wb).ptr), "");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { float x = d[0]; }", wb).ptr), "can't read from writeonly variable 'd'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { d[1] = d[0]; }", wb).ptr), "can't read from writeonly variable 'd'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { d[0] += 1.0; }", wb).ptr), "can't read from writeonly variable 'd'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { d[0]++; }", wb).ptr), "can't read from writeonly variable 'd'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void f(out float x) { x = 1.0; } void main() { f(d[0]); }", wb).ptr), "");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void f(inout float x) { x = 1.0; } void main() { f(d[0]); }", wb).ptr), "can't read from writeonly variable 'd'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s float f() { return d[0]; } void main() { d[0] = f(); }", wb).ptr), "can't read from writeonly variable 'd'");
    const char* wm = "layout(local_size_x=1) in; layout(binding=0) buffer B { writeonly float a; float b; } bb;\n";
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { bb.a = bb.b; }", wm).ptr), "");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { bb.b = bb.a; }", wm).ptr), "can't read from writeonly member 'a'");
    // image memory qualifiers
    const char* wi = "layout(local_size_x=1) in; layout(binding=0, r32ui) writeonly uniform uimage2D img;\n";
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { imageStore(img, imageSize(img), uvec4(1u)); }", wi).ptr), "");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { uvec4 v = imageLoad(img, ivec2(0)); }", wi).ptr), "'imageLoad': can't read from writeonly image 'img'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { imageAtomicAdd(img, ivec2(0), 1u); }", wi).ptr), "'imageAtomicAdd': can't read from writeonly image 'img'");
    const char* ri = "layout(local_size_x=1) in; layout(binding=0, r32ui) readonly uniform uimage2D img;\n";
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { uvec4 v = imageLoad(img, ivec2(0)); }", ri).ptr), "");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { imageStore(img, ivec2(0), uvec4(1u)); }", ri).ptr), "'imageStore': can't write to readonly image 'img'");
    T_EQ_CSTR(cs(_skcc_str_fmt(t_arena(), "%s void main() { imageAtomicExchange(img, ivec2(0), 1u); }", ri).ptr), "'imageAtomicExchange': can't write to readonly image 'img'");
}

// scope stack with the name map: lookup, shadowing, pop, overloads in
// declaration order (the context alone, no AST)
TEST(sema_scope_chain) {
    _skcc_sema_t s = { 0 };
    _skcc_diag_init(&diag, t_arena());
    _skcc_sema_ctx_t c = { .s = &s, .a = t_arena(), .d = &diag, .heads = { .arena = t_arena() } };
    _skcc_src_loc_t loc = { 0 };
    _skcc_sema_push_scope(&c);
    _skcc_sym_t* f1 = _skcc_sema_new_sym(&c, _SKCC_SYM_FUNC, _SKCC_STR("f"), loc);
    _skcc_sym_t* g = _skcc_sema_new_sym(&c, _SKCC_SYM_VAR, _SKCC_STR("g"), loc);
    _skcc_sym_t* f2 = _skcc_sema_new_sym(&c, _SKCC_SYM_FUNC, _SKCC_STR("f"), loc);
    _skcc_sym_t* f3 = _skcc_sema_new_sym(&c, _SKCC_SYM_FUNC, _SKCC_STR("f"), loc);
    _skcc_sema_declare(&c, f1);
    _skcc_sema_declare(&c, g);
    _skcc_sema_declare(&c, f2);
    _skcc_sema_declare(&c, f3);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("f")) == f3);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("g")) == g);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("h")) == 0);
    // a second global 'g' is a redefinition, the first one stays
    _skcc_sema_declare(&c, _skcc_sema_new_sym(&c, _SKCC_SYM_VAR, _SKCC_STR("g"), loc));
    T_EQ_CSTR(sema_first_error(), "redefinition of 'g'");
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("g")) == g);
    // inner scopes hide the names, the overloads stay in declaration order
    _skcc_sema_push_scope(&c);
    _skcc_sym_t* lf = _skcc_sema_new_sym(&c, _SKCC_SYM_VAR, _SKCC_STR("f"), loc);
    _skcc_sema_declare(&c, lf);
    _skcc_sema_push_scope(&c);
    _skcc_sym_t* lg = _skcc_sema_new_sym(&c, _SKCC_SYM_VAR, _SKCC_STR("g"), loc);
    _skcc_sema_declare(&c, lg);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("f")) == lf);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("g")) == lg);
    T_ASSERT(_skcc_sema_lookup_current(&c, _SKCC_STR("g")) == lg);
    T_ASSERT(_skcc_sema_lookup_current(&c, _SKCC_STR("f")) == 0);
    _skcc_sym_list_t ov = _skcc_sema_user_funcs(&c, _SKCC_STR("f"));
    T_EQ_INT(ov.len, 3);
    T_ASSERT((ov.items[0] == f1) && (ov.items[1] == f2) && (ov.items[2] == f3));
    T_EQ_INT(_skcc_sema_user_funcs(&c, _SKCC_STR("g")).len, 0);
    // pop: the older entries are back
    _skcc_sema_pop_scope(&c);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("g")) == g);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("f")) == lf);
    T_ASSERT(_skcc_sema_lookup_current(&c, _SKCC_STR("g")) == 0);
    _skcc_sema_pop_scope(&c);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("f")) == f3);
    T_ASSERT(_skcc_sema_lookup_current(&c, _SKCC_STR("f")) == f3);
    // a name that only an inner scope had is gone
    _skcc_sema_push_scope(&c);
    _skcc_sema_declare(&c, _skcc_sema_new_sym(&c, _SKCC_SYM_VAR, _SKCC_STR("tmp"), loc));
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("tmp")) != 0);
    _skcc_sema_pop_scope(&c);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("tmp")) == 0);
    // overloads declared after the current function are visible only outside of it
    _skcc_sema_push_scope(&c);
    T_EQ_INT(_skcc_sema_user_funcs(&c, _SKCC_STR("f")).len, 3);
    _skcc_sema_pop_scope(&c);
    _skcc_sym_t* f4 = _skcc_sema_new_sym(&c, _SKCC_SYM_FUNC, _SKCC_STR("f"), loc);
    _skcc_sema_declare(&c, f4);
    ov = _skcc_sema_user_funcs(&c, _SKCC_STR("f"));
    T_EQ_INT(ov.len, 4);
    T_ASSERT(ov.items[3] == f4);
    _skcc_sema_pop_scope(&c);
    T_ASSERT(_skcc_sema_lookup(&c, _SKCC_STR("f")) == 0);
}

// scopes in programs: shadowing and the end of a scope
TEST(sema_scopes) {
    T_EQ_CSTR(sema_expr("float x;", "int x = 1; { bool x = true; } x"), "int");
    T_EQ_CSTR(sema_expr("float x;", "{ int x = 1; } x"), "float");
    T_EQ_CSTR(sema_expr("float x;", "int y; { bool x = true; { uint x = 1u; } y = x ? 1 : 0; } x"), "float");
    T_EQ_CSTR(sema_expr("float x; int g(int x) { return x; }", "x"), "float");
    T_EQ_CSTR(sema_expr("", "{ int a; } { int a; } float a; a"), "float");
    T_EQ_CSTR(sema_expr("", "int a; float a"), "error: redefinition of 'a'");
    T_EQ_CSTR(sema_expr("struct S { float v; }; S s;", "{ int S = 1; } S(1.0)"), "S = S(1.0)");
    // a local variable hides the functions with the name
    T_EQ_CSTR(sema_expr("void f() {}", "float f = 1.0; f()"), "error: 'f' is not a function");
    // prototypes and definitions of overloads
    const char* fns = "int f(int); float f(float); int f(int x) { return x; } float f(float x) { return x; }";
    T_EQ_CSTR(sema_expr(fns, "f(1)"), "int");
    T_EQ_CSTR(sema_expr(fns, "f(1.0)"), "float");
    // the index of a function in sema.funcs
    T_EQ_CSTR(fs(fns), "missing 'void main()' function");
    T_EQ_INT(sema_sema.funcs.len, 2);
    for (int i = 0; i < sema_sema.funcs.len; i++) {
        T_EQ_INT(sema_sema.funcs.items[i]->fn.index, i);
    }
}

// a long call chain (each function calls the one before): the name lookup
// and the recursion check are linear in the number of functions
TEST(sema_call_chain) {
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "float f0(float x) { return x * 1.5; }\n");
    const int n = 2000;
    for (int i = 1; i < n; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + 1.0; }\n", i, i - 1);
    }
    _skcc_sb_printf(&sb, "void main() { gl_Position = vec4(f%d(1.0)); }\n", n - 1);
    T_EQ_CSTR(vs(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb))), "");
    T_EQ_INT(sema_sema.funcs.len, n + 1);
    // a recursion at the end of a long chain
    _skcc_sb_clear(&sb);
    _skcc_sb_puts(&sb, "float f0(float x);\n");
    for (int i = 1; i < n; i++) {
        _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + 1.0; }\n", i, i - 1);
    }
    _skcc_sb_printf(&sb, "float f0(float x) { return f%d(x); }\nvoid main() {}\n", n - 1);
    T_EQ_CSTR(vs(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb))), "function 'f0' is recursive (recursion is not allowed)");
}

// first error as "line:col: message", "" when there is none
static _skcc_str_t sema_first_error_at(void) {
    for (int i = 0; i < diag.msgs.len; i++) {
        const _skcc_diag_msg_t* d = &diag.msgs.items[i];
        if (d->kind == _SKCC_DIAG_ERROR) {
            return _skcc_str_fmt(t_arena(), "%d:%d: %.*s", d->loc.line, d->loc.col, _SKCC_STR_ARG(d->msg));
        }
    }
    return _SKCC_STR("");
}

// the recursion check walks the call graph depth first from each function
// in declaration order, calls in order; the error names the first called
// function that is on the walk stack, at its declaration, once
TEST(sema_recursion_walk) {
    // direct
    vs("float f(float x) { return f(x); }\nvoid main() {}");
    T_EQ_CSTR(sema_first_error_at(), "1:7: function 'f' is recursive (recursion is not allowed)");
    // indirect: the walk starts at g (declared first, by its prototype)
    vs("float g(float x);\nfloat f(float x) { return g(x); }\nfloat g(float x) { return f(x); }\nvoid main() { f(1.0); }");
    T_EQ_CSTR(sema_first_error_at(), "1:7: function 'g' is recursive (recursion is not allowed)");
    // late: the acyclic a1, a2 first, then r2 -> r3 -> r1 -> (a2 done) -> r2
    vs("float a1(float x) { return x; }\nfloat a2(float x) { return a1(x); }\nfloat r2(float x);\n"
       "float r1(float x) { return a2(x) + r2(x); }\nfloat r3(float x) { return r1(x); }\n"
       "float r2(float x) { return r3(x); }\nvoid main() { r1(1.0); }");
    T_EQ_CSTR(sema_first_error_at(), "3:7: function 'r2' is recursive (recursion is not allowed)");
    // two cycles: the one found first in call order, one error only
    vs("float y(float x);\nfloat z(float x);\nfloat x1(float x) { return z(x) + y(x); }\n"
       "float y(float x) { return x1(x); }\nfloat z(float x) { return z(x); }\nvoid main() { x1(1.0); }");
    T_EQ_CSTR(sema_first_error_at(), "2:7: function 'z' is recursive (recursion is not allowed)");
    T_EQ_INT(diag.num_errors, 1);
    // functions that main does not call are checked too
    vs("float q(float x);\nfloat p(float x) { return q(x); }\nfloat q(float x) { return p(x); }\nvoid main() {}");
    T_EQ_CSTR(sema_first_error_at(), "1:7: function 'q' is recursive (recursion is not allowed)");
    // a shared callee (diamond) is no recursion
    T_EQ_CSTR(vs("float d(float x) { return x; }\nfloat b(float x) { return d(x); }\nfloat c(float x) { return d(x) + b(x); }\n"
       "void main() { gl_Position = vec4(b(1.0) + c(2.0)); }"), "");
    // a cycle deep in a long chain: f1000 (first in declaration order) is on
    // the stack, 990 calls down, when f10 calls it
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sb_puts(&sb, "float f1000(float x);\nfloat f0(float x) { return x; }\n");
    for (int i = 1; i < 2000; i++) {
        if (i == 10) {
            _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + f1000(x); }\n", i, i - 1);
        } else {
            _skcc_sb_printf(&sb, "float f%d(float x) { return f%d(x) + 1.0; }\n", i, i - 1);
        }
    }
    _skcc_sb_puts(&sb, "void main() { gl_Position = vec4(f1999(1.0)); }\n");
    vs(_skcc_str_cstr(t_arena(), _skcc_sb_str(&sb)));
    T_EQ_CSTR(sema_first_error_at(), "1:7: function 'f1000' is recursive (recursion is not allowed)");
    T_EQ_INT(diag.num_errors, 1);
}

TEST(sema_dump_globals) {
    T_EQ_CSTR(vs("layout(binding=0) uniform P { mat4 mvp; }; in vec4 pos; void main() { gl_Position = mvp * pos; }"), "");
    _skcc_strbuf_t sb;
    _skcc_sb_init(&sb, t_arena());
    _skcc_sema_dump(&sema_sema, &sb);
    const char* expected =
        "global uniform P  binding=0\n"
        "  member mat4 mvp offset=0\n"
        "global in vec4 pos\n"
        "global out vec4 gl_Position builtin\n"
        "root\n"
        "  iface layout(binding=0:int) uniform P\n"
        "    var mat4 mvp\n"
        "  var in vec4 pos\n"
        "  func void main ()\n"
        "    (= gl_Position:vec4 (* mvp:mat4 pos:vec4):vec4):vec4\n";
    T_EQ_CSTR(_skcc_sb_str(&sb), expected);
}

void suite_front_sema(void) {
    RUN(sema_literals);
    RUN(sema_operators);
    RUN(sema_assignment);
    RUN(sema_constructors);
    RUN(sema_init_lists);
    RUN(sema_access);
    RUN(sema_constants);
    RUN(sema_fold_float_to_int);
    RUN(sema_calls);
    RUN(sema_builtin_calls);
    RUN(sema_declarations);
    RUN(sema_functions);
    RUN(sema_statements);
    RUN(sema_scopes);
    RUN(sema_scope_chain);
    RUN(sema_call_chain);
    RUN(sema_recursion_walk);
    RUN(sema_stage_io);
    RUN(sema_blocks);
    RUN(sema_layouts);
    RUN(sema_compute);
    RUN(sema_limits);
    RUN(sema_memory_qualifiers);
    RUN(sema_dump_globals);
}
