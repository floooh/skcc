// LLM maintained
#include "front/input.h"
#include "base/fs.h"

#define MAX_TOKS (64)
#define MAX_INCLUDE_DEPTH (32)

static bool default_read(void* user, arena_t* a, str_t path, str_t* out_text) {
    (void)user;
    return fs_read_file(a, path, out_text);
}

str_t input_strip_comments(arena_t* a, str_t text) {
    char* buf = (char*)arena_alloc(a, (size_t)text.len + 1);
    memcpy(buf, text.ptr, (size_t)text.len);
    enum { NORMAL, LINE, BLOCK } state = NORMAL;
    for (int i = 0; i < text.len; i++) {
        char c = buf[i];
        char next = ((i + 1) < text.len) ? buf[i + 1] : 0;
        switch (state) {
            case NORMAL:
                if ((c == '/') && (next == '/')) {
                    state = LINE;
                    buf[i] = ' ';
                } else if ((c == '/') && (next == '*')) {
                    state = BLOCK;
                    buf[i] = ' ';
                    buf[i + 1] = ' ';
                    i++;
                }
                break;
            case LINE:
                if (c == '\n') {
                    state = NORMAL;
                } else {
                    buf[i] = ' ';
                }
                break;
            case BLOCK:
                if ((c == '*') && (next == '/')) {
                    state = NORMAL;
                    buf[i] = ' ';
                    buf[i + 1] = ' ';
                    i++;
                } else if (c != '\n') {
                    buf[i] = ' ';
                }
                break;
        }
    }
    buf[text.len] = 0;
    str_t r = { buf, text.len };
    return r;
}

static bool is_ws(char c) {
    return (c == ' ') || (c == '\t') || (c == '\r') || (c == '\v') || (c == '\f');
}

// split at whitespace, stores at most max tokens, returns the full count
static int split_tokens(str_t line, str_t* toks, int max) {
    int n = 0;
    int i = 0;
    while (i < line.len) {
        while ((i < line.len) && is_ws(line.ptr[i])) {
            i++;
        }
        if (i >= line.len) {
            break;
        }
        int start = i;
        while ((i < line.len) && !is_ws(line.ptr[i])) {
            i++;
        }
        if (n < max) {
            toks[n] = str_sub(line, start, i - start);
        }
        n++;
    }
    return n;
}

static src_loc_t tok_loc(src_loc_t line_loc, str_t line, str_t tok) {
    src_loc_t loc = line_loc;
    loc.col = (int)(tok.ptr - line.ptr) + 1;
    return loc;
}

// remove a '#pragma sokol' prefix, returns false on error
static bool normalize_pragma(input_t* inp, const input_line_t* line, str_t* toks, int* n) {
    int skip = 0;
    if ((*n >= 2) && str_eq_cstr(toks[0], "#pragma") && str_eq_cstr(toks[1], "sokol")) {
        skip = 2;
    } else if ((*n >= 3) && str_eq_cstr(toks[0], "#") && str_eq_cstr(toks[1], "pragma") && str_eq_cstr(toks[2], "sokol")) {
        skip = 3;
    }
    if (skip == 0) {
        return true;
    }
    if ((*n <= skip) || (toks[skip].ptr[0] != '@')) {
        str_t got = (*n > skip) ? toks[skip] : STR("");
        diag_error(inp->diag, line->loc, "'#pragma sokol' should be followed by a @tag, got `%.*s`.", STR_ARG(got));
        return false;
    }
    int num = SKCC_MIN(*n, MAX_TOKS);
    for (int i = skip; i < num; i++) {
        toks[i - skip] = toks[i];
    }
    *n -= skip;
    return true;
}

static bool load_file(input_t* inp, str_t path, src_loc_t incl_loc, int* stack, int depth) {
    int file = diag_add_file(inp->diag, path);
    for (int i = 0; i < depth; i++) {
        if (stack[i] == file) {
            diag_error(inp->diag, incl_loc, "Detected @include file cycle: '%.*s'", STR_ARG(path));
            return false;
        }
    }
    if (depth >= MAX_INCLUDE_DEPTH) {
        diag_error(inp->diag, incl_loc, "@include nesting too deep: '%.*s'", STR_ARG(path));
        return false;
    }
    str_t text;
    if (!inp->read_fn(inp->read_user, inp->arena, path, &text)) {
        if (depth == 0) {
            src_loc_t loc = { file, 0, 0 };
            diag_error(inp->diag, loc, "Failed to open input file '%.*s'", STR_ARG(path));
        } else {
            diag_error(inp->diag, incl_loc, "Failed to open @include file '%.*s'", STR_ARG(path));
        }
        return false;
    }
    text = input_strip_comments(inp->arena, text);
    stack[depth] = file;
    int line_nr = 1;
    int start = 0;
    for (int i = 0; i <= text.len; i++) {
        if ((i < text.len) && (text.ptr[i] != '\n')) {
            continue;
        }
        if ((i == text.len) && (start == text.len)) {
            break;  // no extra empty line after a final line end
        }
        int end = i;
        if ((end > start) && (text.ptr[end - 1] == '\r')) {
            end--;
        }
        input_line_t line = { str_sub(text, start, end - start), { file, line_nr, 0 } };
        str_t toks[MAX_TOKS];
        int n = split_tokens(line.text, toks, MAX_TOKS);
        if (!normalize_pragma(inp, &line, toks, &n)) {
            return false;
        }
        if ((n > 0) && str_eq_cstr(toks[0], "@include")) {
            if (n != 2) {
                diag_error(inp->diag, line.loc, "@include tag must have exactly one arg (@include filename).");
                return false;
            }
            str_t incl_path = fs_join(inp->arena, inp->base_dir, toks[1]);
            if (!load_file(inp, incl_path, tok_loc(line.loc, line.text, toks[1]), stack, depth + 1)) {
                return false;
            }
        } else {
            arr_push(inp->arena, &inp->lines, line);
        }
        start = i + 1;
        line_nr++;
    }
    return true;
}

int input_find_snippet(const input_t* inp, str_t name) {
    for (int i = 0; i < inp->snippets.len; i++) {
        if (str_eq(inp->snippets.items[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static bool is_valid_ctype_glsl_type(str_t t) {
    static const char* types[] = {
        "float", "vec2", "vec3", "vec4", "bool", "bvec2", "bvec3", "bvec4",
        "int", "ivec2", "ivec3", "ivec4", "uint", "uvec2", "uvec3", "uvec4",
        "mat2", "mat3", "mat4",
        "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4", "mat4x2", "mat4x3", "mat4x4",
        "int64_t", "uint64_t",
    };
    for (int i = 0; i < SKCC_COUNTOF(types); i++) {
        if (str_eq_cstr(t, types[i])) {
            return true;
        }
    }
    return false;
}

static const char* sample_type_names[SAMPLE_TYPE_NUM] = { "float", "unfilterable_float", "sint", "uint", "depth" };
static const char* sampler_type_names[SAMPLER_TYPE_NUM] = { "filtering", "nonfiltering", "comparison" };

const char* sample_type_name(sample_type_t t) {
    SKCC_ASSERT((t >= 0) && (t < SAMPLE_TYPE_NUM));
    return sample_type_names[t];
}

const char* sampler_type_name(sampler_type_t t) {
    SKCC_ASSERT((t >= 0) && (t < SAMPLER_TYPE_NUM));
    return sampler_type_names[t];
}

const char* snippet_kind_name(snippet_kind_t k) {
    switch (k) {
        case SNIPPET_BLOCK: return "block";
        case SNIPPET_VS: return "vs";
        case SNIPPET_FS: return "fs";
        case SNIPPET_CS: return "cs";
        default: SKCC_ASSERT_UNREACHABLE();
    }
}

static int find_name(const char** names, int num, str_t s) {
    for (int i = 0; i < num; i++) {
        if (str_eq_cstr(s, names[i])) {
            return i;
        }
    }
    return -1;
}

static bool parse_int_value(str_t s, bool allow_neg, int64_t min, int64_t max, int64_t* out) {
    bool neg = false;
    if (allow_neg && (s.len > 0) && (s.ptr[0] == '-')) {
        neg = true;
        s = str_sub(s, 1, s.len - 1);
    }
    int base = 10;
    if ((s.len > 2) && (s.ptr[0] == '0') && ((s.ptr[1] == 'x') || (s.ptr[1] == 'X'))) {
        base = 16;
        s = str_sub(s, 2, s.len - 2);
    }
    if ((s.len == 0) || (s.len > 20)) {
        return false;
    }
    int64_t v = 0;
    for (int i = 0; i < s.len; i++) {
        char c = s.ptr[i];
        int d;
        if ((c >= '0') && (c <= '9')) {
            d = c - '0';
        } else if ((base == 16) && (c >= 'a') && (c <= 'f')) {
            d = c - 'a' + 10;
        } else if ((base == 16) && (c >= 'A') && (c <= 'F')) {
            d = c - 'A' + 10;
        } else {
            return false;
        }
        v = v * base + d;
        if (v > (int64_t)0xFFFFFFFF + 1) {
            return false;
        }
    }
    if (neg) {
        v = -v;
    }
    if ((v < min) || (v > max)) {
        return false;
    }
    *out = v;
    return true;
}

static bool parse_const_tag(input_t* inp, const input_line_t* line, const str_t* toks, int n, bool in_snippet) {
    diag_t* d = inp->diag;
    if (n != 4) {
        diag_error(d, line->loc, "@const tag must have exactly 3 args (@const type name value)");
        return false;
    }
    if (in_snippet) {
        diag_error(d, line->loc, "@const tag cannot be inside a tag block (missing @end?).");
        return false;
    }
    input_const_t c = { CONST_TYPE_INT, toks[2], 0, line->loc };
    if (str_eq_cstr(toks[1], "int")) {
        c.type = CONST_TYPE_INT;
    } else if (str_eq_cstr(toks[1], "uint")) {
        c.type = CONST_TYPE_UINT;
    } else if (str_eq_cstr(toks[1], "bool")) {
        c.type = CONST_TYPE_BOOL;
    } else {
        diag_error(d, line->loc, "first arg of @const tag must be one of int|uint|bool");
        return false;
    }
    if (!str_is_ident(c.name)) {
        diag_error(d, line->loc, "@const name '%.*s' is not a valid identifier", STR_ARG(c.name));
        return false;
    }
    if (str_starts_with(c.name, STR("gl_"))) {
        diag_error(d, line->loc, "@const name '%.*s' must not start with 'gl_' (reserved in GLSL)", STR_ARG(c.name));
        return false;
    }
    for (int i = 0; i < inp->consts.len; i++) {
        if (str_eq(inp->consts.items[i].name, c.name)) {
            diag_error(d, line->loc, "duplicate @const '%.*s' (const names must be unique)", STR_ARG(c.name));
            return false;
        }
    }
    str_t val = toks[3];
    bool ok;
    switch (c.type) {
        case CONST_TYPE_BOOL:
            ok = str_eq_cstr(val, "true") || str_eq_cstr(val, "false");
            c.value = str_eq_cstr(val, "true") ? 1 : 0;
            if (!ok) {
                diag_error(d, line->loc, "value of bool @const '%.*s' must be 'true' or 'false' (got '%.*s')", STR_ARG(c.name), STR_ARG(val));
            }
            break;
        case CONST_TYPE_INT:
            ok = parse_int_value(val, true, INT32_MIN, INT32_MAX, &c.value);
            if (!ok) {
                diag_error(d, line->loc, "value of int @const '%.*s' must be a valid 32-bit integer (got '%.*s')", STR_ARG(c.name), STR_ARG(val));
            }
            break;
        case CONST_TYPE_UINT:
            ok = parse_int_value(val, false, 0, UINT32_MAX, &c.value);
            if (!ok) {
                diag_error(d, line->loc, "value of uint @const '%.*s' must be a valid 32-bit integer (got '%.*s')", STR_ARG(c.name), STR_ARG(val));
            }
            break;
        default:
            SKCC_ASSERT_UNREACHABLE();
            ok = false;
            break;
    }
    if (ok) {
        arr_push(inp->arena, &inp->consts, c);
    }
    return ok;
}

static bool parse_type_tag(input_t* inp, const input_line_t* line, const str_t* toks, int n, bool is_sampler) {
    diag_t* d = inp->diag;
    const char* tag = is_sampler ? "@sampler_type" : "@image_sample_type";
    const char* what = is_sampler ? "sampler" : "texture";
    const char* valid = is_sampler ? "filtering|nonfiltering|comparison" : "float|unfilterable_float|sint|uint|depth";
    if (n != 3) {
        diag_error(d, line->loc, "%s must have 2 args (%s [%s] %s)", tag, tag, what, valid);
        return false;
    }
    input_type_tag_t t = { toks[1], 0, line->loc };
    input_type_tag_arr_t* tags = is_sampler ? &inp->sampler_types : &inp->image_sample_types;
    for (int i = 0; i < tags->len; i++) {
        if (str_eq(tags->items[i].name, t.name)) {
            diag_error(d, line->loc, "duplicate %s (%s name must be unique)", tag, what);
            return false;
        }
    }
    t.type = is_sampler ? find_name(sampler_type_names, SAMPLER_TYPE_NUM, toks[2]) : find_name(sample_type_names, SAMPLE_TYPE_NUM, toks[2]);
    if (t.type < 0) {
        diag_error(d, line->loc, "second arg of %s tag must be one of %s", tag, valid);
        return false;
    }
    arr_push(inp->arena, tags, t);
    return true;
}

static bool parse_options_tag(input_t* inp, const input_line_t* line, const str_t* toks, int n, int cur) {
    diag_t* d = inp->diag;
    if (n < 2) {
        diag_error(d, line->loc, "%.*s must have at least 1 arg ('fixup_clipspace', 'flip_vert_y')", STR_ARG(toks[0]));
        return false;
    }
    if ((cur < 0) || (inp->snippets.items[cur].kind != SNIPPET_VS)) {
        diag_error(d, line->loc, "%.*s must be inside a @vs block", STR_ARG(toks[0]));
        return false;
    }
    opts_lang_t lang = str_eq_cstr(toks[0], "@glsl_options") ? OPTS_GLSL : (str_eq_cstr(toks[0], "@hlsl_options") ? OPTS_HLSL : OPTS_MSL);
    for (int i = 1; i < SKCC_MIN(n, MAX_TOKS); i++) {
        if (str_eq_cstr(toks[i], "fixup_clipspace")) {
            inp->snippets.items[cur].opts[lang] |= INPUT_OPT_FIXUP_CLIPSPACE;
        } else if (str_eq_cstr(toks[i], "flip_vert_y")) {
            inp->snippets.items[cur].opts[lang] |= INPUT_OPT_FLIP_VERT_Y;
        } else {
            diag_error(d, line->loc, "unknown option '%.*s' (must be 'fixup_clipspace', 'flip_vert_y')", STR_ARG(toks[i]));
            return false;
        }
    }
    return true;
}

static bool open_snippet(input_t* inp, const input_line_t* line, const str_t* toks, int n, int* cur, snippet_kind_t kind) {
    diag_t* d = inp->diag;
    const char* tag = (kind == SNIPPET_BLOCK) ? "@block" : (kind == SNIPPET_VS) ? "@vs" : (kind == SNIPPET_FS) ? "@fs" : "@cs";
    if (n != 2) {
        diag_error(d, line->loc, "%s tag must have exactly one arg (%s name).", tag, tag);
        return false;
    }
    if (*cur >= 0) {
        diag_error(d, line->loc, "%s tag cannot be inside other tag block (missing @end?).", tag);
        return false;
    }
    if (input_find_snippet(inp, toks[1]) >= 0) {
        diag_error(d, line->loc, "@block, @vs, @fs and @cs tag names must be unique (%s %.*s).", tag, STR_ARG(toks[1]));
        return false;
    }
    input_snippet_t s;
    memset(&s, 0, sizeof(s));
    s.kind = kind;
    s.name = toks[1];
    s.loc = line->loc;
    arr_push(inp->arena, &inp->snippets, s);
    *cur = inp->snippets.len - 1;
    return true;
}

static bool find_stage(input_t* inp, const input_line_t* line, str_t name, snippet_kind_t kind, str_t prog, int* out) {
    int i = input_find_snippet(inp, name);
    if ((i < 0) || (inp->snippets.items[i].kind != kind) || !inp->snippets.items[i].closed) {
        diag_error(inp->diag, line->loc, "@%s '%.*s' not found for @program '%.*s'.", snippet_kind_name(kind), STR_ARG(name), STR_ARG(prog));
        return false;
    }
    *out = i;
    return true;
}

static bool parse_program_tag(input_t* inp, const input_line_t* line, const str_t* toks, int n, int cur) {
    diag_t* d = inp->diag;
    if ((n != 3) && (n != 4)) {
        diag_error(d, line->loc, "@program tag must have 2 or 3 args (@program name [vs_name fs_name]|[cs_name]).");
        return false;
    }
    if (cur >= 0) {
        diag_error(d, line->loc, "@program tag cannot be inside a block tag.");
        return false;
    }
    for (int i = 0; i < inp->programs.len; i++) {
        if (str_eq(inp->programs.items[i].name, toks[1])) {
            diag_error(d, line->loc, "@program '%.*s' already defined.", STR_ARG(toks[1]));
            return false;
        }
    }
    input_program_t p = { toks[1], -1, -1, -1, line->loc };
    if (n == 4) {
        if (!find_stage(inp, line, toks[2], SNIPPET_VS, p.name, &p.vs) || !find_stage(inp, line, toks[3], SNIPPET_FS, p.name, &p.fs)) {
            return false;
        }
    } else {
        if (!find_stage(inp, line, toks[2], SNIPPET_CS, p.name, &p.cs)) {
            return false;
        }
    }
    arr_push(inp->arena, &inp->programs, p);
    return true;
}

static bool outside_block_check(input_t* inp, const input_line_t* line, const char* tag, int cur) {
    if (cur >= 0) {
        diag_error(inp->diag, line->loc, "%s tag cannot be inside a tag block (missing @end?).", tag);
        return false;
    }
    return true;
}

static bool parse_line(input_t* inp, int line_index, int* cur) {
    diag_t* d = inp->diag;
    const input_line_t* line = &inp->lines.items[line_index];
    str_t toks[MAX_TOKS];
    int n = split_tokens(line->text, toks, MAX_TOKS);
    if (!normalize_pragma(inp, line, toks, &n)) {
        return false;
    }
    if ((n == 0) || (toks[0].ptr[0] != '@')) {
        if (*cur >= 0) {
            arr_push(inp->arena, &inp->snippets.items[*cur].lines, line_index);
        }
        return true;
    }
    str_t tag = toks[0];
    if (str_eq_cstr(tag, "@module")) {
        if (n != 2) {
            diag_error(d, line->loc, "@module tag must have exactly one arg (@lib name)");
            return false;
        }
        if (!outside_block_check(inp, line, "@module", *cur)) {
            return false;
        }
        if (inp->module.len > 0) {
            diag_error(d, line->loc, "only one @module tag per file allowed.");
            return false;
        }
        inp->module = toks[1];
    } else if (str_eq_cstr(tag, "@ctype")) {
        if (n != 3) {
            diag_error(d, line->loc, "@ctype tag must have exactly two args (@ctype glsltype ctype)");
            return false;
        }
        if (!outside_block_check(inp, line, "@ctype", *cur)) {
            return false;
        }
        if (!is_valid_ctype_glsl_type(toks[1])) {
            diag_error(d, line->loc, "first arg of @ctype tag must be one of float|vec[2..4]|bool|bvec[2..4]|int|ivec[2..4]|uint|uvec[2..4]|mat[2..4]|mat[2..4]x[1..4]|int64_t|uint64_t");
            return false;
        }
        for (int i = 0; i < inp->ctypes.len; i++) {
            if (str_eq(inp->ctypes.items[i].glsl_type, toks[1])) {
                diag_error(d, line->loc, "type '%.*s' already defined!", STR_ARG(toks[1]));
                return false;
            }
        }
        input_ctype_t ct = { toks[1], toks[2], line->loc };
        arr_push(inp->arena, &inp->ctypes, ct);
    } else if (str_eq_cstr(tag, "@header")) {
        if (n < 2) {
            diag_error(d, line->loc, "@header tag must have at least one arg (@header ...)");
            return false;
        }
        if (!outside_block_check(inp, line, "@header", *cur)) {
            return false;
        }
        const char* rest = tag.ptr + tag.len;
        str_t text = { rest, (int)((line->text.ptr + line->text.len) - rest) };
        arr_push(inp->arena, &inp->headers, str_trim(text));
    } else if (str_eq_cstr(tag, "@block")) {
        return open_snippet(inp, line, toks, n, cur, SNIPPET_BLOCK);
    } else if (str_eq_cstr(tag, "@vs")) {
        return open_snippet(inp, line, toks, n, cur, SNIPPET_VS);
    } else if (str_eq_cstr(tag, "@fs")) {
        return open_snippet(inp, line, toks, n, cur, SNIPPET_FS);
    } else if (str_eq_cstr(tag, "@cs")) {
        return open_snippet(inp, line, toks, n, cur, SNIPPET_CS);
    } else if (str_eq_cstr(tag, "@include_block")) {
        if (n != 2) {
            diag_error(d, line->loc, "@include_block tag must have exactly one arg (@include_block block_name).");
            return false;
        }
        if (*cur < 0) {
            diag_error(d, line->loc, "@include_block must be inside a @block, @vs or @fs block.");
            return false;
        }
        int src = input_find_snippet(inp, toks[1]);
        if ((src < 0) || (inp->snippets.items[src].kind != SNIPPET_BLOCK) || !inp->snippets.items[src].closed) {
            diag_error(d, line->loc, "@block '%.*s' not found for including.", STR_ARG(toks[1]));
            return false;
        }
        for (int i = 0; i < inp->snippets.items[src].lines.len; i++) {
            arr_push(inp->arena, &inp->snippets.items[*cur].lines, inp->snippets.items[src].lines.items[i]);
        }
    } else if (str_eq_cstr(tag, "@end")) {
        if (n != 1) {
            diag_error(d, line->loc, "@end tag must be the only word in a line.");
            return false;
        }
        if (*cur < 0) {
            diag_error(d, line->loc, "@end tag must come after a @block, @vs or @fs tag.");
            return false;
        }
        inp->snippets.items[*cur].closed = true;
        *cur = -1;
    } else if (str_eq_cstr(tag, "@program")) {
        return parse_program_tag(inp, line, toks, n, *cur);
    } else if (str_eq_cstr(tag, "@glsl_options") || str_eq_cstr(tag, "@hlsl_options") || str_eq_cstr(tag, "@msl_options")) {
        return parse_options_tag(inp, line, toks, n, *cur);
    } else if (str_eq_cstr(tag, "@image_sample_type")) {
        return parse_type_tag(inp, line, toks, n, false);
    } else if (str_eq_cstr(tag, "@sampler_type")) {
        return parse_type_tag(inp, line, toks, n, true);
    } else if (str_eq_cstr(tag, "@const")) {
        return parse_const_tag(inp, line, toks, n, *cur >= 0);
    } else {
        diag_error(d, line->loc, "unknown meta tag: %.*s", STR_ARG(tag));
        return false;
    }
    return true;
}

bool input_parse(input_t* inp, arena_t* a, diag_t* d, str_t path, input_read_fn read_fn, void* user) {
    memset(inp, 0, sizeof(*inp));
    inp->arena = a;
    inp->diag = d;
    inp->read_fn = read_fn ? read_fn : default_read;
    inp->read_user = user;
    inp->root_path = str_dup(a, path);
    inp->base_dir = fs_dirname(inp->root_path);
    int stack[MAX_INCLUDE_DEPTH];
    src_loc_t no_loc = { DIAG_FILE_SKCC, 0, 0 };
    if (!load_file(inp, inp->root_path, no_loc, stack, 0)) {
        return false;
    }
    int cur = -1;
    for (int i = 0; i < inp->lines.len; i++) {
        if (!parse_line(inp, i, &cur)) {
            return false;
        }
    }
    if (cur >= 0) {
        src_loc_t loc = (inp->lines.len > 0) ? arr_last(&inp->lines).loc : no_loc;
        diag_error(d, loc, "final @end missing.");
        return false;
    }
    if (inp->programs.len == 0) {
        src_loc_t loc = { diag_add_file(d, inp->root_path), 0, 0 };
        diag_error(d, loc, "no @program tag found (at least one is required).");
        return false;
    }
    return true;
}

static void add_line(strbuf_t* sb, input_source_t* out, arena_t* a, str_t text, src_loc_t loc) {
    sb_put(sb, text);
    sb_putc(sb, '\n');
    arr_push(a, &out->line_locs, loc);
}

void input_assemble(const input_t* inp, int snippet, family_t family, const str_t* defines, int num_defines, arena_t* a, input_source_t* out) {
    SKCC_ASSERT((snippet >= 0) && (snippet < inp->snippets.len));
    memset(out, 0, sizeof(*out));
    strbuf_t sb;
    sb_init(&sb, a);
    src_loc_t loc = { DIAG_FILE_SKCC, 0, 0 };
    const char* def = family_define(family);
    if (def) {
        loc.line++;
        add_line(&sb, out, a, str_fmt(a, "#define %s (1)", def), loc);
    }
    for (int i = 0; i < num_defines; i++) {
        loc.line++;
        add_line(&sb, out, a, str_fmt(a, "#define %.*s (1)", STR_ARG(defines[i])), loc);
    }
    for (int i = 0; i < inp->consts.len; i++) {
        const input_const_t* c = &inp->consts.items[i];
        str_t line;
        switch (c->type) {
            case CONST_TYPE_INT:
                line = str_fmt(a, "const int %.*s = %lld;", STR_ARG(c->name), (long long)c->value);
                break;
            case CONST_TYPE_UINT:
                line = str_fmt(a, "const uint %.*s = %lluu;", STR_ARG(c->name), (unsigned long long)c->value);
                break;
            case CONST_TYPE_BOOL:
                line = str_fmt(a, "const bool %.*s = %s;", STR_ARG(c->name), c->value ? "true" : "false");
                break;
            default:
                SKCC_ASSERT_UNREACHABLE();
                line = STR("");
                break;
        }
        add_line(&sb, out, a, line, c->loc);
    }
    const input_snippet_t* s = &inp->snippets.items[snippet];
    for (int i = 0; i < s->lines.len; i++) {
        const input_line_t* l = &inp->lines.items[s->lines.items[i]];
        add_line(&sb, out, a, l->text, l->loc);
    }
    out->text = sb_str(&sb);
}

static void dump_loc(const input_t* inp, strbuf_t* sb, src_loc_t loc) {
    str_t path = diag_file_path(inp->diag, loc.file);
    int slash = str_rfind_char(path, '/');
    if (slash >= 0) {
        path = str_sub(path, slash + 1, path.len - slash - 1);
    }
    sb_printf(sb, "%.*s:%d", STR_ARG(path), loc.line);
}

void input_dump(const input_t* inp, strbuf_t* sb) {
    sb_printf(sb, "module: %.*s\n", STR_ARG(inp->module));
    for (int i = 0; i < inp->headers.len; i++) {
        sb_printf(sb, "header: %.*s\n", STR_ARG(inp->headers.items[i]));
    }
    for (int i = 0; i < inp->ctypes.len; i++) {
        sb_printf(sb, "ctype: %.*s => %.*s\n", STR_ARG(inp->ctypes.items[i].glsl_type), STR_ARG(inp->ctypes.items[i].c_type));
    }
    for (int i = 0; i < inp->consts.len; i++) {
        const input_const_t* c = &inp->consts.items[i];
        const char* t = (c->type == CONST_TYPE_INT) ? "int" : (c->type == CONST_TYPE_UINT) ? "uint" : "bool";
        sb_printf(sb, "const: %s %.*s %lld\n", t, STR_ARG(c->name), (long long)c->value);
    }
    for (int i = 0; i < inp->image_sample_types.len; i++) {
        const input_type_tag_t* t = &inp->image_sample_types.items[i];
        sb_printf(sb, "image_sample_type: %.*s %s\n", STR_ARG(t->name), sample_type_name((sample_type_t)t->type));
    }
    for (int i = 0; i < inp->sampler_types.len; i++) {
        const input_type_tag_t* t = &inp->sampler_types.items[i];
        sb_printf(sb, "sampler_type: %.*s %s\n", STR_ARG(t->name), sampler_type_name((sampler_type_t)t->type));
    }
    for (int i = 0; i < inp->snippets.len; i++) {
        const input_snippet_t* s = &inp->snippets.items[i];
        sb_printf(sb, "snippet: %s %.*s (", snippet_kind_name(s->kind), STR_ARG(s->name));
        dump_loc(inp, sb, s->loc);
        sb_printf(sb, ") lines=%d opts=%x,%x,%x\n", s->lines.len, s->opts[OPTS_GLSL], s->opts[OPTS_HLSL], s->opts[OPTS_MSL]);
    }
    for (int i = 0; i < inp->programs.len; i++) {
        const input_program_t* p = &inp->programs.items[i];
        sb_printf(sb, "program: %.*s", STR_ARG(p->name));
        if (p->cs >= 0) {
            sb_printf(sb, " cs=%.*s\n", STR_ARG(inp->snippets.items[p->cs].name));
        } else {
            sb_printf(sb, " vs=%.*s fs=%.*s\n", STR_ARG(inp->snippets.items[p->vs].name), STR_ARG(inp->snippets.items[p->fs].name));
        }
    }
}
