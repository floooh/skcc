// LLM maintained
#include "front/types.h"
#include <stdio.h>

// --- type names ---

typedef struct {
    type_kind_t kind;       // TYPE_VOID..TYPE_DOUBLE for scalars, TYPE_VECTOR, ...
    type_kind_t scalar;     // vector, matrix: scalar kind; opaque: sampled kind
    int n;                  // vector size, matrix columns
    int rows;
    type_dim_t dim;
    bool arrayed;
    bool ms;
    bool shadow;
    bool int64;
} name_desc_t;

static bool eat(str_t* s, const char* prefix) {
    str_t p = str_from_cstr(prefix);
    if (str_starts_with(*s, p)) {
        *s = str_sub(*s, p.len, s->len - p.len);
        return true;
    }
    return false;
}

static bool is_digit_234(char c) {
    return (c >= '2') && (c <= '4');
}

typedef struct {
    const char* name;
    type_dim_t dim;
    bool arrayed;
    bool ms;
} dim_name_t;

static const dim_name_t dim_names[] = {
    { "1D", DIM_1D, false, false },
    { "2D", DIM_2D, false, false },
    { "3D", DIM_3D, false, false },
    { "Cube", DIM_CUBE, false, false },
    { "2DRect", DIM_RECT, false, false },
    { "1DArray", DIM_1D, true, false },
    { "2DArray", DIM_2D, true, false },
    { "CubeArray", DIM_CUBE, true, false },
    { "Buffer", DIM_BUFFER, false, false },
    { "2DMS", DIM_2D, false, true },
    { "2DMSArray", DIM_2D, true, true },
};

static bool parse_dim(str_t s, bool shadow_ok, name_desc_t* d) {
    if (shadow_ok && str_ends_with(s, STR("Shadow"))) {
        s = str_sub(s, 0, s.len - 6);
        d->shadow = true;
    }
    for (int i = 0; i < SKCC_COUNTOF(dim_names); i++) {
        if (str_eq_cstr(s, dim_names[i].name)) {
            d->dim = dim_names[i].dim;
            d->arrayed = dim_names[i].arrayed;
            d->ms = dim_names[i].ms;
            // no shadow forms for 3D, Buffer and MS
            return !d->shadow || ((d->dim != DIM_3D) && (d->dim != DIM_BUFFER) && !d->ms);
        }
    }
    return false;
}

// opaque type name without the i/u prefix
static bool parse_opaque_base(str_t s, bool has_prefix, name_desc_t* d) {
    if (eat(&s, "sampler")) {
        d->kind = TYPE_SAMPLED;
        return parse_dim(s, !has_prefix, d);
    }
    if (eat(&s, "texture")) {
        d->kind = TYPE_TEXTURE;
        return parse_dim(s, false, d);
    }
    if (eat(&s, "image")) {
        d->kind = TYPE_IMAGE;
        return parse_dim(s, false, d);
    }
    if (eat(&s, "subpassInput")) {
        d->kind = TYPE_SUBPASS;
        d->dim = DIM_SUBPASS;
        d->ms = (s.len > 0);
        return (s.len == 0) || str_eq_cstr(s, "MS");
    }
    return false;
}

static bool parse_name(str_t s, name_desc_t* d) {
    memset(d, 0, sizeof(*d));
    static const struct { const char* name; type_kind_t kind; } basic[] = {
        { "void", TYPE_VOID }, { "bool", TYPE_BOOL }, { "int", TYPE_INT }, { "uint", TYPE_UINT },
        { "float", TYPE_FLOAT }, { "double", TYPE_DOUBLE },
    };
    for (int i = 0; i < SKCC_COUNTOF(basic); i++) {
        if (str_eq_cstr(s, basic[i].name)) {
            d->kind = basic[i].kind;
            return true;
        }
    }
    if (str_eq_cstr(s, "sampler") || str_eq_cstr(s, "samplerShadow")) {
        d->kind = TYPE_SAMPLER;
        d->shadow = (s.len > 7);
        return true;
    }
    if (str_eq_cstr(s, "int64_t") || str_eq_cstr(s, "uint64_t")) {
        d->int64 = true;
        return true;
    }
    // vectors
    str_t v = s;
    type_kind_t scalar = TYPE_FLOAT;
    if (eat(&v, "i64") || eat(&v, "u64")) {
        d->int64 = true;
    } else if (eat(&v, "d")) {
        scalar = TYPE_DOUBLE;
    } else if (eat(&v, "b")) {
        scalar = TYPE_BOOL;
    } else if (eat(&v, "i")) {
        scalar = TYPE_INT;
    } else if (eat(&v, "u")) {
        scalar = TYPE_UINT;
    }
    if (eat(&v, "vec")) {
        if ((v.len == 1) && is_digit_234(v.ptr[0])) {
            d->kind = TYPE_VECTOR;
            d->scalar = scalar;
            d->n = v.ptr[0] - '0';
            return true;
        }
        return false;
    }
    // matrices
    str_t m = s;
    d->scalar = eat(&m, "d") ? TYPE_DOUBLE : TYPE_FLOAT;
    if (eat(&m, "mat")) {
        if ((m.len == 0) || !is_digit_234(m.ptr[0])) {
            return false;
        }
        d->kind = TYPE_MATRIX;
        d->n = m.ptr[0] - '0';
        if (m.len == 1) {
            d->rows = d->n;
            return true;
        }
        if ((m.len == 3) && (m.ptr[1] == 'x') && is_digit_234(m.ptr[2])) {
            d->rows = m.ptr[2] - '0';
            return true;
        }
        return false;
    }
    // opaque types
    d->scalar = TYPE_FLOAT;
    if (parse_opaque_base(s, false, d)) {
        return true;
    }
    str_t o = s;
    if (eat(&o, "i")) {
        d->scalar = TYPE_INT;
    } else if (eat(&o, "u")) {
        d->scalar = TYPE_UINT;
    } else {
        return false;
    }
    d->shadow = false;
    return parse_opaque_base(o, true, d);
}

bool types_is_builtin_name(str_t name) {
    name_desc_t d;
    return parse_name(name, &d);
}

bool types_is_int64_name(str_t name) {
    name_desc_t d;
    return parse_name(name, &d) && d.int64;
}

// --- type construction ---

static type_t* new_type(types_t* ts, type_kind_t kind) {
    type_t* t = ARENA_NEW(ts->arena, type_t);
    t->kind = kind;
    t->id = ts->next_id++;
    return t;
}

void types_init(types_t* ts, arena_t* a) {
    memset(ts, 0, sizeof(*ts));
    ts->arena = a;
    for (int k = TYPE_VOID; k <= TYPE_DOUBLE; k++) {
        ts->scalars[k] = new_type(ts, (type_kind_t)k);
    }
}

const type_t* types_scalar(types_t* ts, type_kind_t kind) {
    SKCC_ASSERT((kind >= TYPE_VOID) && (kind <= TYPE_DOUBLE));
    return ts->scalars[kind];
}

const type_t* types_vector(types_t* ts, type_kind_t scalar, int n) {
    SKCC_ASSERT((scalar >= TYPE_BOOL) && (scalar <= TYPE_DOUBLE) && (n >= 1) && (n <= 4));
    if (n == 1) {
        return ts->scalars[scalar];
    }
    if (!ts->vectors[scalar][n]) {
        type_t* t = new_type(ts, TYPE_VECTOR);
        t->elem = ts->scalars[scalar];
        t->count = n;
        ts->vectors[scalar][n] = t;
    }
    return ts->vectors[scalar][n];
}

const type_t* types_matrix(types_t* ts, type_kind_t scalar, int cols, int rows) {
    SKCC_ASSERT(((scalar == TYPE_FLOAT) || (scalar == TYPE_DOUBLE)) && (cols >= 2) && (cols <= 4) && (rows >= 2) && (rows <= 4));
    int d = (scalar == TYPE_DOUBLE) ? 1 : 0;
    if (!ts->matrices[d][cols][rows]) {
        type_t* t = new_type(ts, TYPE_MATRIX);
        t->elem = types_vector(ts, scalar, rows);
        t->count = cols;
        ts->matrices[d][cols][rows] = t;
    }
    return ts->matrices[d][cols][rows];
}

const type_t* types_array(types_t* ts, const type_t* elem, int count) {
    SKCC_ASSERT(elem && (count >= 0));
    for (int i = 0; i < ts->others.len; i++) {
        const type_t* t = ts->others.items[i];
        if ((t->kind == TYPE_ARRAY) && (t->elem == elem) && (t->count == count)) {
            return t;
        }
    }
    type_t* t = new_type(ts, TYPE_ARRAY);
    t->elem = elem;
    t->count = count;
    arr_push(ts->arena, &ts->others, t);
    return t;
}

const type_t* types_opaque(types_t* ts, type_kind_t kind, type_kind_t sampled, type_dim_t dim, bool arrayed, bool ms, bool shadow) {
    SKCC_ASSERT((kind >= TYPE_SAMPLER) && (kind <= TYPE_SUBPASS));
    const type_t* elem = (kind == TYPE_SAMPLER) ? 0 : ts->scalars[sampled];
    for (int i = 0; i < ts->others.len; i++) {
        const type_t* t = ts->others.items[i];
        if ((t->kind == kind) && (t->elem == elem) && (t->dim == dim) && (t->arrayed == arrayed) && (t->ms == ms) && (t->shadow == shadow)) {
            return t;
        }
    }
    type_t* t = new_type(ts, kind);
    t->elem = elem;
    t->dim = dim;
    t->arrayed = arrayed;
    t->ms = ms;
    t->shadow = shadow;
    arr_push(ts->arena, &ts->others, t);
    return t;
}

type_t* types_new_struct(types_t* ts, str_t name, int num_members) {
    type_t* t = new_type(ts, TYPE_STRUCT);
    t->name = name;
    t->num_members = num_members;
    t->members = ARENA_NEW_N(ts->arena, type_member_t, (num_members > 0) ? num_members : 1);
    arr_push(ts->arena, &ts->others, t);
    return t;
}

const type_t* types_from_name(types_t* ts, str_t name) {
    name_desc_t d;
    if (!parse_name(name, &d) || d.int64) {
        return 0;
    }
    switch (d.kind) {
        case TYPE_VECTOR:
            return types_vector(ts, d.scalar, d.n);
        case TYPE_MATRIX:
            return types_matrix(ts, d.scalar, d.n, d.rows);
        case TYPE_SAMPLER:
            return types_opaque(ts, TYPE_SAMPLER, TYPE_VOID, DIM_1D, false, false, d.shadow);
        case TYPE_TEXTURE:
        case TYPE_SAMPLED:
        case TYPE_IMAGE:
        case TYPE_SUBPASS:
            return types_opaque(ts, d.kind, d.scalar, d.dim, d.arrayed, d.ms, d.shadow);
        default:
            return types_scalar(ts, d.kind);
    }
}

static const char* scalar_names[] = { "void", "bool", "int", "uint", "float", "double" };
static const char* vector_prefix[] = { "", "b", "i", "u", "", "d" };

void types_put_name(strbuf_t* sb, const type_t* t) {
    switch (t->kind) {
        case TYPE_VOID:
        case TYPE_BOOL:
        case TYPE_INT:
        case TYPE_UINT:
        case TYPE_FLOAT:
        case TYPE_DOUBLE:
            sb_puts(sb, scalar_names[t->kind]);
            break;
        case TYPE_VECTOR:
            sb_printf(sb, "%svec%d", vector_prefix[t->elem->kind], t->count);
            break;
        case TYPE_MATRIX: {
            const char* p = (t->elem->elem->kind == TYPE_DOUBLE) ? "d" : "";
            if (t->count == t->elem->count) {
                sb_printf(sb, "%smat%d", p, t->count);
            } else {
                sb_printf(sb, "%smat%dx%d", p, t->count, t->elem->count);
            }
            break;
        }
        case TYPE_ARRAY: {
            // element type name, then dimensions outer first
            const type_t* e = t;
            while (e->kind == TYPE_ARRAY) {
                e = e->elem;
            }
            types_put_name(sb, e);
            for (e = t; e->kind == TYPE_ARRAY; e = e->elem) {
                if (e->count > 0) {
                    sb_printf(sb, "[%d]", e->count);
                } else {
                    sb_puts(sb, "[]");
                }
            }
            break;
        }
        case TYPE_STRUCT:
            if (t->name.len > 0) {
                sb_put(sb, t->name);
            } else {
                sb_puts(sb, "struct");
            }
            break;
        case TYPE_SAMPLER:
            sb_puts(sb, t->shadow ? "samplerShadow" : "sampler");
            break;
        case TYPE_TEXTURE:
        case TYPE_SAMPLED:
        case TYPE_IMAGE:
        case TYPE_SUBPASS: {
            sb_puts(sb, (t->elem->kind == TYPE_INT) ? "i" : (t->elem->kind == TYPE_UINT) ? "u" : "");
            static const char* base[] = { "texture", "sampler", "image", "subpassInput" };
            sb_puts(sb, base[t->kind - TYPE_TEXTURE]);
            if (t->kind == TYPE_SUBPASS) {
                sb_puts(sb, t->ms ? "MS" : "");
                break;
            }
            for (int i = 0; i < SKCC_COUNTOF(dim_names); i++) {
                const dim_name_t* d = &dim_names[i];
                if ((d->dim == t->dim) && (d->arrayed == t->arrayed) && (d->ms == t->ms)) {
                    sb_puts(sb, d->name);
                    break;
                }
            }
            sb_puts(sb, t->shadow ? "Shadow" : "");
            break;
        }
        default:
            SKCC_ASSERT_UNREACHABLE();
            break;
    }
}

str_t types_name(arena_t* a, const type_t* t) {
    strbuf_t sb;
    sb_init(&sb, a);
    types_put_name(&sb, t);
    return sb_str(&sb);
}

// --- queries ---

bool types_is_scalar(const type_t* t) {
    return (t->kind >= TYPE_BOOL) && (t->kind <= TYPE_DOUBLE);
}

bool types_is_vector(const type_t* t) {
    return t->kind == TYPE_VECTOR;
}

bool types_is_matrix(const type_t* t) {
    return t->kind == TYPE_MATRIX;
}

bool types_is_basic(const type_t* t) {
    return types_is_scalar(t) || (t->kind == TYPE_VECTOR) || (t->kind == TYPE_MATRIX);
}

bool types_is_numeric(const type_t* t) {
    return types_is_basic(t) && (types_base(t) != TYPE_BOOL);
}

bool types_is_integer(const type_t* t) {
    return (types_is_scalar(t) || types_is_vector(t)) && ((types_base(t) == TYPE_INT) || (types_base(t) == TYPE_UINT));
}

bool types_is_float(const type_t* t) {
    return types_is_basic(t) && ((types_base(t) == TYPE_FLOAT) || (types_base(t) == TYPE_DOUBLE));
}

bool types_is_opaque(const type_t* t) {
    return (t->kind >= TYPE_SAMPLER) && (t->kind <= TYPE_SUBPASS);
}

bool types_contains_opaque(const type_t* t) {
    if (types_is_opaque(t)) {
        return true;
    }
    if (t->kind == TYPE_ARRAY) {
        return types_contains_opaque(t->elem);
    }
    if (t->kind == TYPE_STRUCT) {
        for (int i = 0; i < t->num_members; i++) {
            if (types_contains_opaque(t->members[i].type)) {
                return true;
            }
        }
    }
    return false;
}

bool types_contains_kind(const type_t* t, type_kind_t scalar) {
    if (types_is_basic(t)) {
        return types_base(t) == scalar;
    }
    if (t->kind == TYPE_ARRAY) {
        return types_contains_kind(t->elem, scalar);
    }
    if (t->kind == TYPE_STRUCT) {
        for (int i = 0; i < t->num_members; i++) {
            if (types_contains_kind(t->members[i].type, scalar)) {
                return true;
            }
        }
    }
    return false;
}

bool types_has_unsized(const type_t* t) {
    if (t->kind == TYPE_ARRAY) {
        return (t->count == 0) || types_has_unsized(t->elem);
    }
    if (t->kind == TYPE_STRUCT) {
        for (int i = 0; i < t->num_members; i++) {
            if (types_has_unsized(t->members[i].type)) {
                return true;
            }
        }
    }
    return false;
}

type_kind_t types_base(const type_t* t) {
    switch (t->kind) {
        case TYPE_VECTOR:
            return t->elem->kind;
        case TYPE_MATRIX:
            return t->elem->elem->kind;
        default:
            SKCC_ASSERT(t->kind <= TYPE_DOUBLE);
            return t->kind;
    }
}

int types_components(const type_t* t) {
    switch (t->kind) {
        case TYPE_VECTOR:
            return t->count;
        case TYPE_MATRIX:
            return t->count * t->elem->count;
        default:
            SKCC_ASSERT(types_is_scalar(t));
            return 1;
    }
}

int types_rows(const type_t* t) {
    return (t->kind == TYPE_VECTOR) ? t->count : (t->kind == TYPE_MATRIX) ? t->elem->count : 1;
}

int types_cols(const type_t* t) {
    return (t->kind == TYPE_MATRIX) ? t->count : 1;
}

const type_t* types_with_base(types_t* ts, const type_t* t, type_kind_t scalar) {
    if (t->kind == TYPE_MATRIX) {
        return types_matrix(ts, scalar, t->count, t->elem->count);
    }
    return types_vector(ts, scalar, types_rows(t));
}

const type_t* types_index_result(const type_t* t) {
    SKCC_ASSERT((t->kind == TYPE_VECTOR) || (t->kind == TYPE_MATRIX) || (t->kind == TYPE_ARRAY));
    return t->elem;
}

int types_flat_size(const type_t* t) {
    if (types_is_basic(t)) {
        return types_components(t);
    }
    if (t->kind == TYPE_ARRAY) {
        int n = types_flat_size(t->elem);
        return ((n < 0) || (t->count == 0)) ? -1 : n * t->count;
    }
    if (t->kind == TYPE_STRUCT) {
        int sum = 0;
        for (int i = 0; i < t->num_members; i++) {
            int n = types_flat_size(t->members[i].type);
            if (n < 0) {
                return -1;
            }
            sum += n;
        }
        return sum;
    }
    return -1;
}

// --- conversions ---

static int scalar_rank(type_kind_t from, type_kind_t to) {
    if (from == to) {
        return 0;
    }
    if ((from == TYPE_FLOAT) && (to == TYPE_DOUBLE)) {
        return 1;
    }
    if (((from == TYPE_INT) || (from == TYPE_UINT)) && (to == TYPE_FLOAT)) {
        return 2;
    }
    if ((from == TYPE_INT) && (to == TYPE_UINT)) {
        return 3;
    }
    if (((from == TYPE_INT) || (from == TYPE_UINT)) && (to == TYPE_DOUBLE)) {
        return 4;
    }
    return -1;
}

int types_conversion_rank(const type_t* from, const type_t* to) {
    if (from == to) {
        return 0;
    }
    if (!types_is_basic(from) || !types_is_basic(to)) {
        return -1;
    }
    bool same_shape = (types_is_scalar(from) && types_is_scalar(to)) || (from->kind == to->kind);
    if (!same_shape || (types_rows(from) != types_rows(to)) || (types_cols(from) != types_cols(to))) {
        return -1;
    }
    return scalar_rank(types_base(from), types_base(to));
}

bool types_can_convert(const type_t* from, const type_t* to) {
    return types_conversion_rank(from, to) >= 0;
}

// --- memory layout ---

static int round_up(int v, int a) {
    return ((v + a - 1) / a) * a;
}

type_layout_t types_layout(const type_t* t, layout_rule_t rule, bool row_major) {
    type_layout_t l;
    memset(&l, 0, sizeof(l));
    switch (t->kind) {
        case TYPE_BOOL:
        case TYPE_INT:
        case TYPE_UINT:
        case TYPE_FLOAT:
            l.size = l.align = 4;
            break;
        case TYPE_DOUBLE:
            l.size = l.align = 8;
            break;
        case TYPE_VECTOR: {
            int s = (t->elem->kind == TYPE_DOUBLE) ? 8 : 4;
            l.size = s * t->count;
            l.align = s * ((t->count == 2) ? 2 : 4);
            break;
        }
        case TYPE_MATRIX: {
            // an array of column vectors, or row vectors when row major
            int s = (t->elem->elem->kind == TYPE_DOUBLE) ? 8 : 4;
            int n = row_major ? t->count : t->elem->count;
            int num = row_major ? t->elem->count : t->count;
            int align = s * ((n == 2) ? 2 : 4);
            if (rule == LAYOUT_STD140) {
                align = round_up(align, 16);
            }
            l.align = align;
            l.matrix_stride = round_up(s * n, align);
            l.size = l.matrix_stride * num;
            break;
        }
        case TYPE_ARRAY: {
            type_layout_t e = types_layout(t->elem, rule, row_major);
            int align = e.align;
            if (rule == LAYOUT_STD140) {
                align = round_up(align, 16);
            }
            l.align = align;
            l.array_stride = round_up(e.size, align);
            l.matrix_stride = e.matrix_stride;
            l.size = l.array_stride * t->count;
            break;
        }
        case TYPE_STRUCT: {
            int offset = 0;
            int align = 1;
            for (int i = 0; i < t->num_members; i++) {
                type_layout_t m = types_layout(t->members[i].type, rule, row_major);
                offset = round_up(offset, m.align) + m.size;
                align = SKCC_MAX(align, m.align);
            }
            if (rule == LAYOUT_STD140) {
                align = round_up(align, 16);
            }
            l.align = align;
            l.size = round_up(offset, align);
            break;
        }
        default:
            SKCC_ASSERT_UNREACHABLE();
            break;
    }
    return l;
}

// --- constants ---

const_val_t* types_new_const(arena_t* a, const type_t* t) {
    int n = types_flat_size(t);
    SKCC_ASSERT(n > 0);
    const_val_t* c = ARENA_NEW(a, const_val_t);
    c->type = t;
    c->count = n;
    c->v = ARENA_NEW_N(a, scalar_val_t, n);
    return c;
}

type_kind_t types_flat_kind(const type_t* t, int index) {
    if (types_is_basic(t)) {
        return types_base(t);
    }
    if (t->kind == TYPE_ARRAY) {
        int elem_size = types_flat_size(t->elem);
        SKCC_ASSERT(elem_size > 0);     // sema rejects empty structs
        return types_flat_kind(t->elem, index % elem_size);
    }
    SKCC_ASSERT(t->kind == TYPE_STRUCT);
    for (int i = 0; i < t->num_members; i++) {
        int n = types_flat_size(t->members[i].type);
        if (index < n) {
            return types_flat_kind(t->members[i].type, index);
        }
        index -= n;
    }
    SKCC_ASSERT_UNREACHABLE();
}

double types_val_as_double(type_kind_t k, scalar_val_t v) {
    switch (k) {
        case TYPE_BOOL: return v.b ? 1.0 : 0.0;
        case TYPE_INT: return (double)v.i;
        case TYPE_UINT: return (double)v.u;
        case TYPE_FLOAT: return (double)v.f;
        case TYPE_DOUBLE: return v.d;
        default: SKCC_ASSERT_UNREACHABLE();
    }
}

int64_t types_val_as_int(type_kind_t k, scalar_val_t v) {
    switch (k) {
        case TYPE_BOOL: return v.b ? 1 : 0;
        case TYPE_INT: return v.i;
        case TYPE_UINT: return v.u;
        case TYPE_FLOAT: return (int64_t)v.f;
        case TYPE_DOUBLE: return (int64_t)v.d;
        default: SKCC_ASSERT_UNREACHABLE();
    }
}

scalar_val_t types_val_convert(type_kind_t from, type_kind_t to, scalar_val_t v) {
    scalar_val_t r;
    memset(&r, 0, sizeof(r));
    if (from == to) {
        return v;
    }
    bool from_float = (from == TYPE_FLOAT) || (from == TYPE_DOUBLE);
    switch (to) {
        case TYPE_BOOL:
            r.b = from_float ? (types_val_as_double(from, v) != 0.0) : (types_val_as_int(from, v) != 0);
            break;
        case TYPE_INT:
            r.i = (from == TYPE_UINT) ? (int32_t)v.u : (int32_t)types_val_as_int(from, v);
            break;
        case TYPE_UINT:
            if (from_float) {
                // negative float to uint: through int, as most compilers do
                double d = types_val_as_double(from, v);
                r.u = (d < 0.0) ? (uint32_t)(int32_t)d : (uint32_t)d;
            } else {
                r.u = (uint32_t)types_val_as_int(from, v);
            }
            break;
        case TYPE_FLOAT:
            r.f = (float)types_val_as_double(from, v);
            break;
        case TYPE_DOUBLE:
            r.d = types_val_as_double(from, v);
            break;
        default:
            SKCC_ASSERT_UNREACHABLE();
            break;
    }
    return r;
}

static void put_scalar(strbuf_t* sb, type_kind_t k, scalar_val_t v) {
    switch (k) {
        case TYPE_BOOL:
            sb_puts(sb, v.b ? "true" : "false");
            break;
        case TYPE_INT:
            sb_printf(sb, "%d", v.i);
            break;
        case TYPE_UINT:
            sb_printf(sb, "%uu", v.u);
            break;
        case TYPE_FLOAT:
        case TYPE_DOUBLE: {
            char buf[64];
            snprintf(buf, sizeof(buf), (k == TYPE_FLOAT) ? "%.9g" : "%.17g", types_val_as_double(k, v));
            sb_puts(sb, buf);
            if (!strpbrk(buf, ".eEn")) {
                sb_puts(sb, ".0");
            }
            if (k == TYPE_DOUBLE) {
                sb_puts(sb, "lf");
            }
            break;
        }
        default:
            SKCC_ASSERT_UNREACHABLE();
            break;
    }
}

static int put_value(strbuf_t* sb, const type_t* t, const scalar_val_t* v) {
    if (types_is_scalar(t)) {
        put_scalar(sb, t->kind, v[0]);
        return 1;
    }
    types_put_name(sb, t);
    sb_putc(sb, '(');
    int n = 0;
    if (types_is_basic(t)) {
        type_kind_t k = types_base(t);
        for (n = 0; n < types_components(t); n++) {
            sb_puts(sb, (n > 0) ? ", " : "");
            put_scalar(sb, k, v[n]);
        }
    } else if (t->kind == TYPE_ARRAY) {
        for (int i = 0; i < t->count; i++) {
            sb_puts(sb, (i > 0) ? ", " : "");
            n += put_value(sb, t->elem, v + n);
        }
    } else {
        SKCC_ASSERT(t->kind == TYPE_STRUCT);
        for (int i = 0; i < t->num_members; i++) {
            sb_puts(sb, (i > 0) ? ", " : "");
            n += put_value(sb, t->members[i].type, v + n);
        }
    }
    sb_putc(sb, ')');
    return n;
}

void types_put_const(strbuf_t* sb, const const_val_t* c) {
    put_value(sb, c->type, c->v);
}
