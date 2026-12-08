// LLM maintained
// input: read annotated GLSL, parse @tags, resolve @include, assemble
// shader sources with a line map. See .claude/spec/02-input-format.md.
#pragma once
#include "base/diag.h"
#include "base/target.h"

typedef enum {
    SNIPPET_BLOCK,
    SNIPPET_VS,
    SNIPPET_FS,
    SNIPPET_CS,
} snippet_kind_t;

// option bits for @glsl_options, @hlsl_options, @msl_options
enum {
    INPUT_OPT_FIXUP_CLIPSPACE = (1 << 0),
    INPUT_OPT_FLIP_VERT_Y = (1 << 1),
};

typedef enum {
    OPTS_GLSL,
    OPTS_HLSL,
    OPTS_MSL,
    OPTS_NUM,
} opts_lang_t;

typedef enum {
    SAMPLE_TYPE_FLOAT,
    SAMPLE_TYPE_UNFILTERABLE_FLOAT,
    SAMPLE_TYPE_SINT,
    SAMPLE_TYPE_UINT,
    SAMPLE_TYPE_DEPTH,
    SAMPLE_TYPE_NUM,
} sample_type_t;

typedef enum {
    SAMPLER_TYPE_FILTERING,
    SAMPLER_TYPE_NONFILTERING,
    SAMPLER_TYPE_COMPARISON,
    SAMPLER_TYPE_NUM,
} sampler_type_t;

typedef enum {
    CONST_TYPE_INT,
    CONST_TYPE_UINT,
    CONST_TYPE_BOOL,
} const_type_t;

typedef ARR(int) int_arr_t;

typedef struct {
    str_t text;         // line text, comments removed, no line end
    src_loc_t loc;      // origin
} input_line_t;

typedef struct {
    snippet_kind_t kind;
    str_t name;
    src_loc_t loc;
    int_arr_t lines;    // indices into input_t.lines
    uint32_t opts[OPTS_NUM];
    bool closed;
} input_snippet_t;

typedef struct {
    str_t name;
    int vs, fs, cs;     // snippet indices, -1 when unused
    src_loc_t loc;
} input_program_t;

typedef struct {
    str_t glsl_type;
    str_t c_type;
    src_loc_t loc;
} input_ctype_t;

typedef struct {
    str_t name;
    int type;           // sample_type_t or sampler_type_t
    src_loc_t loc;
} input_type_tag_t;

typedef ARR(input_type_tag_t) input_type_tag_arr_t;

typedef struct {
    const_type_t type;
    str_t name;
    int64_t value;
    src_loc_t loc;
} input_const_t;

// file reader, returns false when the file can't be read
typedef bool (*input_read_fn)(void* user, arena_t* a, str_t path, str_t* out_text);

typedef struct {
    arena_t* arena;
    diag_t* diag;
    input_read_fn read_fn;
    void* read_user;
    str_t root_path;
    str_t base_dir;
    str_t module;
    ARR(input_line_t) lines;
    ARR(input_snippet_t) snippets;
    ARR(input_program_t) programs;
    ARR(input_ctype_t) ctypes;
    ARR(str_t) headers;
    input_type_tag_arr_t image_sample_types;
    input_type_tag_arr_t sampler_types;
    ARR(input_const_t) consts;
} input_t;

// assembled shader source for one snippet and target family
typedef struct {
    str_t text;
    ARR(src_loc_t) line_locs;   // origin of each line (0-based index)
} input_source_t;

// read and parse a file; read_fn NULL uses the file system
bool input_parse(input_t* inp, arena_t* a, diag_t* d, str_t path, input_read_fn read_fn, void* user);
// snippet index by name, or -1
int input_find_snippet(const input_t* inp, str_t name);
// make the source text for a snippet (see spec: shader source assembly)
void input_assemble(const input_t* inp, int snippet, family_t family, const str_t* defines, int num_defines, arena_t* a, input_source_t* out);
// replace comments with spaces, keep line ends
str_t input_strip_comments(arena_t* a, str_t text);
const char* snippet_kind_name(snippet_kind_t k);
const char* sample_type_name(sample_type_t t);
const char* sampler_type_name(sampler_type_t t);
// human readable dump for --x-stop-after input
void input_dump(const input_t* inp, strbuf_t* sb);
