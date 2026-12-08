// LLM maintained
#include "front/builtins.h"

static const char* fn_names[BI_NUM] = {
    "",
#define BUILTIN_NAME(id, name) #name,
    BUILTIN_FUNCS(BUILTIN_NAME)
#undef BUILTIN_NAME
};

builtin_fn_t builtins_fn_by_name(str_t name) {
    for (int i = 1; i < BI_NUM; i++) {
        if (str_eq_cstr(name, fn_names[i])) {
            return (builtin_fn_t)i;
        }
    }
    return BI_NONE;
}

const char* builtins_fn_name(builtin_fn_t fn) {
    SKCC_ASSERT((fn > BI_NONE) && (fn < BI_NUM));
    return fn_names[fn];
}

// --- prototype table ---
//
// One prototype per line: "[@f |@c ]ret name(params)". A parameter can
// start with 'out', 'inout' or 'const'. Generic types:
//   genF genD genI genU genB    float/double/int/uint/bool, scalar and vec2..4
//   vec dvec ivec uvec bvec     vec2..4 forms
//   smat dsmat                  square matrices
//   mat dmat                    all matrices matCxR
//   matT dmatT                  transposed matrix matRxC
//   colv dcolv, rowv drowv      column vector (R), row vector (C) of mat
// @f: fragment stage only, @c: compute stage only.
static const char* protos[] = {
    // 8.1 angle and trigonometry
    "genF radians(genF)", "genF degrees(genF)", "genF sin(genF)", "genF cos(genF)", "genF tan(genF)",
    "genF asin(genF)", "genF acos(genF)", "genF atan(genF, genF)", "genF atan(genF)",
    "genF sinh(genF)", "genF cosh(genF)", "genF tanh(genF)", "genF asinh(genF)", "genF acosh(genF)", "genF atanh(genF)",
    // 8.2 exponential
    "genF pow(genF, genF)", "genF exp(genF)", "genF log(genF)", "genF exp2(genF)", "genF log2(genF)",
    "genF sqrt(genF)", "genD sqrt(genD)", "genF inversesqrt(genF)", "genD inversesqrt(genD)",
    // 8.3 common
    "genF abs(genF)", "genI abs(genI)", "genD abs(genD)",
    "genF sign(genF)", "genI sign(genI)", "genD sign(genD)",
    "genF floor(genF)", "genD floor(genD)", "genF trunc(genF)", "genD trunc(genD)",
    "genF round(genF)", "genD round(genD)", "genF roundEven(genF)", "genD roundEven(genD)",
    "genF ceil(genF)", "genD ceil(genD)", "genF fract(genF)", "genD fract(genD)",
    "genF mod(genF, float)", "genF mod(genF, genF)", "genD mod(genD, double)", "genD mod(genD, genD)",
    "genF modf(genF, out genF)", "genD modf(genD, out genD)",
    "genF min(genF, genF)", "genF min(genF, float)", "genD min(genD, genD)", "genD min(genD, double)",
    "genI min(genI, genI)", "genI min(genI, int)", "genU min(genU, genU)", "genU min(genU, uint)",
    "genF max(genF, genF)", "genF max(genF, float)", "genD max(genD, genD)", "genD max(genD, double)",
    "genI max(genI, genI)", "genI max(genI, int)", "genU max(genU, genU)", "genU max(genU, uint)",
    "genF clamp(genF, genF, genF)", "genF clamp(genF, float, float)",
    "genD clamp(genD, genD, genD)", "genD clamp(genD, double, double)",
    "genI clamp(genI, genI, genI)", "genI clamp(genI, int, int)",
    "genU clamp(genU, genU, genU)", "genU clamp(genU, uint, uint)",
    "genF mix(genF, genF, genF)", "genF mix(genF, genF, float)",
    "genD mix(genD, genD, genD)", "genD mix(genD, genD, double)",
    "genF mix(genF, genF, genB)", "genD mix(genD, genD, genB)", "genI mix(genI, genI, genB)",
    "genU mix(genU, genU, genB)", "genB mix(genB, genB, genB)",
    "genF step(genF, genF)", "genF step(float, genF)", "genD step(genD, genD)", "genD step(double, genD)",
    "genF smoothstep(genF, genF, genF)", "genF smoothstep(float, float, genF)",
    "genD smoothstep(genD, genD, genD)", "genD smoothstep(double, double, genD)",
    "genB isnan(genF)", "genB isnan(genD)", "genB isinf(genF)", "genB isinf(genD)",
    "genI floatBitsToInt(genF)", "genU floatBitsToUint(genF)",
    "genF intBitsToFloat(genI)", "genF uintBitsToFloat(genU)",
    "genF fma(genF, genF, genF)", "genD fma(genD, genD, genD)",
    "genF frexp(genF, out genI)", "genD frexp(genD, out genI)",
    "genF ldexp(genF, genI)", "genD ldexp(genD, genI)",
    // 8.4 packing
    "uint packUnorm2x16(vec2)", "uint packSnorm2x16(vec2)", "uint packUnorm4x8(vec4)", "uint packSnorm4x8(vec4)",
    "vec2 unpackUnorm2x16(uint)", "vec2 unpackSnorm2x16(uint)", "vec4 unpackUnorm4x8(uint)", "vec4 unpackSnorm4x8(uint)",
    "uint packHalf2x16(vec2)", "vec2 unpackHalf2x16(uint)",
    "double packDouble2x32(uvec2)", "uvec2 unpackDouble2x32(double)",
    // 8.5 geometric
    "float length(genF)", "double length(genD)", "float distance(genF, genF)", "double distance(genD, genD)",
    "float dot(genF, genF)", "double dot(genD, genD)", "vec3 cross(vec3, vec3)", "dvec3 cross(dvec3, dvec3)",
    "genF normalize(genF)", "genD normalize(genD)",
    "genF faceforward(genF, genF, genF)", "genD faceforward(genD, genD, genD)",
    "genF reflect(genF, genF)", "genD reflect(genD, genD)",
    "genF refract(genF, genF, float)", "genD refract(genD, genD, double)",
    // 8.6 matrix
    "mat matrixCompMult(mat, mat)", "dmat matrixCompMult(dmat, dmat)",
    "mat outerProduct(colv, rowv)", "dmat outerProduct(dcolv, drowv)",
    "matT transpose(mat)", "dmatT transpose(dmat)",
    "float determinant(smat)", "double determinant(dsmat)",
    "smat inverse(smat)", "dsmat inverse(dsmat)",
    // 8.7 vector relational
    "bvec lessThan(vec, vec)", "bvec lessThan(dvec, dvec)", "bvec lessThan(ivec, ivec)", "bvec lessThan(uvec, uvec)",
    "bvec lessThanEqual(vec, vec)", "bvec lessThanEqual(dvec, dvec)", "bvec lessThanEqual(ivec, ivec)", "bvec lessThanEqual(uvec, uvec)",
    "bvec greaterThan(vec, vec)", "bvec greaterThan(dvec, dvec)", "bvec greaterThan(ivec, ivec)", "bvec greaterThan(uvec, uvec)",
    "bvec greaterThanEqual(vec, vec)", "bvec greaterThanEqual(dvec, dvec)", "bvec greaterThanEqual(ivec, ivec)", "bvec greaterThanEqual(uvec, uvec)",
    "bvec equal(vec, vec)", "bvec equal(dvec, dvec)", "bvec equal(ivec, ivec)", "bvec equal(uvec, uvec)", "bvec equal(bvec, bvec)",
    "bvec notEqual(vec, vec)", "bvec notEqual(dvec, dvec)", "bvec notEqual(ivec, ivec)", "bvec notEqual(uvec, uvec)", "bvec notEqual(bvec, bvec)",
    "bool any(bvec)", "bool all(bvec)", "bvec not(bvec)",
    // 8.8 integer
    "genU uaddCarry(genU, genU, out genU)", "genU usubBorrow(genU, genU, out genU)",
    "void umulExtended(genU, genU, out genU, out genU)", "void imulExtended(genI, genI, out genI, out genI)",
    "genI bitfieldExtract(genI, int, int)", "genU bitfieldExtract(genU, int, int)",
    "genI bitfieldInsert(genI, genI, int, int)", "genU bitfieldInsert(genU, genU, int, int)",
    "genI bitfieldReverse(genI)", "genU bitfieldReverse(genU)",
    "genI bitCount(genI)", "genI bitCount(genU)", "genI findLSB(genI)", "genI findLSB(genU)",
    "genI findMSB(genI)", "genI findMSB(genU)",
    // 8.11 atomic memory
    "uint atomicAdd(inout uint, uint)", "int atomicAdd(inout int, int)",
    "uint atomicMin(inout uint, uint)", "int atomicMin(inout int, int)",
    "uint atomicMax(inout uint, uint)", "int atomicMax(inout int, int)",
    "uint atomicAnd(inout uint, uint)", "int atomicAnd(inout int, int)",
    "uint atomicOr(inout uint, uint)", "int atomicOr(inout int, int)",
    "uint atomicXor(inout uint, uint)", "int atomicXor(inout int, int)",
    "uint atomicExchange(inout uint, uint)", "int atomicExchange(inout int, int)",
    "uint atomicCompSwap(inout uint, uint, uint)", "int atomicCompSwap(inout int, int, int)",
    // 8.13 derivatives
    "@f genF dFdx(genF)", "@f genF dFdy(genF)", "@f genF dFdxFine(genF)", "@f genF dFdyFine(genF)",
    "@f genF dFdxCoarse(genF)", "@f genF dFdyCoarse(genF)",
    "@f genF fwidth(genF)", "@f genF fwidthFine(genF)", "@f genF fwidthCoarse(genF)",
    // 8.14 interpolation
    "@f genF interpolateAtCentroid(genF)", "@f genF interpolateAtSample(genF, int)",
    "@f genF interpolateAtOffset(genF, vec2)",
    // 8.16, 8.17 invocation and memory control
    "@c void barrier()", "void memoryBarrier()", "void memoryBarrierBuffer()",
    "@c void memoryBarrierShared()", "void memoryBarrierImage()", "@c void groupMemoryBarrier()",
};

typedef struct {
    builtins_t* b;
    int n;          // N axis
    int cols;       // matrix axis
    int rows;
} expand_t;

static bool tok_is(str_t t, const char* s) {
    return str_eq_cstr(t, s);
}

// type of one word of a prototype for the current expansion
static const type_t* proto_type(expand_t* e, str_t w) {
    types_t* ts = e->b->types;
    static const struct { const char* gen; const char* vec; type_kind_t kind; } gens[] = {
        { "genF", "vec", TYPE_FLOAT }, { "genD", "dvec", TYPE_DOUBLE }, { "genI", "ivec", TYPE_INT },
        { "genU", "uvec", TYPE_UINT }, { "genB", "bvec", TYPE_BOOL },
    };
    for (int i = 0; i < SKCC_COUNTOF(gens); i++) {
        if (tok_is(w, gens[i].gen) || tok_is(w, gens[i].vec)) {
            return types_vector(ts, gens[i].kind, e->n);
        }
    }
    type_kind_t k = (w.ptr[0] == 'd') ? TYPE_DOUBLE : TYPE_FLOAT;
    str_t m = (k == TYPE_DOUBLE) ? str_sub(w, 1, w.len - 1) : w;
    if (tok_is(m, "smat")) {
        return types_matrix(ts, k, e->n, e->n);
    }
    if (tok_is(m, "mat")) {
        return types_matrix(ts, k, e->cols, e->rows);
    }
    if (tok_is(m, "matT")) {
        return types_matrix(ts, k, e->rows, e->cols);
    }
    if (tok_is(m, "colv")) {
        return types_vector(ts, k, e->rows);
    }
    if (tok_is(m, "rowv")) {
        return types_vector(ts, k, e->cols);
    }
    const type_t* t = types_from_name(ts, w);
    SKCC_ASSERT(t);
    return t;
}

// next word (letters, digits, '_') or punctuation char in s at *pos
static str_t next_word(str_t s, int* pos) {
    while ((*pos < s.len) && (s.ptr[*pos] == ' ')) {
        (*pos)++;
    }
    int start = *pos;
    while ((*pos < s.len) && ((s.ptr[*pos] == '_') || ((s.ptr[*pos] | 32) >= 'a' && (s.ptr[*pos] | 32) <= 'z') || (s.ptr[*pos] >= '0' && s.ptr[*pos] <= '9'))) {
        (*pos)++;
    }
    if ((*pos == start) && (*pos < s.len)) {
        (*pos)++;
    }
    return str_sub(s, start, *pos - start);
}

static void add_sig(builtins_t* b, builtin_sig_arr_t* out, const builtin_sig_t* sig) {
    for (int i = 0; i < out->len; i++) {
        const builtin_sig_t* o = &out->items[i];
        if (o->num_params != sig->num_params) {
            continue;
        }
        bool same = true;
        for (int p = 0; p < sig->num_params; p++) {
            same &= (o->params[p] == sig->params[p]);
        }
        if (same) {
            return;
        }
    }
    arr_push(b->arena, out, *sig);
}

static void expand_proto(expand_t* e, builtin_fn_t fn, str_t text, uint32_t stages, builtin_sig_arr_t* out) {
    builtin_sig_t sig;
    memset(&sig, 0, sizeof(sig));
    sig.fn = fn;
    sig.stages = stages;
    int pos = 0;
    sig.ret = proto_type(e, next_word(text, &pos));
    next_word(text, &pos);  // name
    next_word(text, &pos);  // '('
    for (;;) {
        str_t w = next_word(text, &pos);
        if (tok_is(w, ")")) {
            break;
        }
        if (tok_is(w, ",")) {
            continue;
        }
        uint8_t flags = 0;
        if (tok_is(w, "out")) {
            flags = BPARAM_OUT;
            w = next_word(text, &pos);
        } else if (tok_is(w, "inout")) {
            flags = BPARAM_INOUT;
            w = next_word(text, &pos);
        } else if (tok_is(w, "const")) {
            flags = BPARAM_CONST;
            w = next_word(text, &pos);
        }
        SKCC_ASSERT(sig.num_params < BUILTIN_MAX_PARAMS);
        sig.flags[sig.num_params] = flags;
        sig.params[sig.num_params++] = proto_type(e, w);
    }
    add_sig(e->b, out, &sig);
}

static void lookup_protos(builtins_t* b, str_t name, builtin_fn_t fn, builtin_sig_arr_t* out) {
    for (int i = 0; i < SKCC_COUNTOF(protos); i++) {
        str_t text = str_from_cstr(protos[i]);
        uint32_t stages = STAGE_ALL;
        if (str_starts_with(text, STR("@f "))) {
            stages = STAGE_BIT(STAGE_FS);
            text = str_sub(text, 3, text.len - 3);
        } else if (str_starts_with(text, STR("@c "))) {
            stages = STAGE_BIT(STAGE_CS);
            text = str_sub(text, 3, text.len - 3);
        }
        int pos = 0;
        next_word(text, &pos);
        if (!str_eq(next_word(text, &pos), name)) {
            continue;
        }
        // which axes does the prototype use?
        bool gen = false, vec = false, mat = false, smat = false;
        pos = 0;
        for (str_t w = next_word(text, &pos); w.len > 0; w = next_word(text, &pos)) {
            gen |= str_starts_with(w, STR("gen"));
            vec |= tok_is(w, "vec") || tok_is(w, "dvec") || tok_is(w, "ivec") || tok_is(w, "uvec") || tok_is(w, "bvec");
            smat |= tok_is(w, "smat") || tok_is(w, "dsmat");
            mat |= tok_is(w, "mat") || tok_is(w, "dmat") || tok_is(w, "matT") || tok_is(w, "dmatT");
        }
        expand_t e = { b, 1, 2, 2 };
        if (mat) {
            for (e.cols = 2; e.cols <= 4; e.cols++) {
                for (e.rows = 2; e.rows <= 4; e.rows++) {
                    expand_proto(&e, fn, text, stages, out);
                }
            }
        } else if (gen || vec || smat) {
            for (e.n = gen ? 1 : 2; e.n <= 4; e.n++) {
                expand_proto(&e, fn, text, stages, out);
            }
        } else {
            expand_proto(&e, fn, text, stages, out);
        }
    }
}

// --- texture and image functions ---

typedef struct {
    builtins_t* b;
    builtin_sig_arr_t* out;
    builtin_fn_t fn;
    const type_t* s;    // sampler or image type
    int sz;             // coordinates without the array layer (cube: 3)
    int c;              // coordinates with the array layer
    builtin_sig_t sig;
} tex_gen_t;

static const type_t* fvec(tex_gen_t* g, int n) {
    return types_vector(g->b->types, TYPE_FLOAT, n);
}

static const type_t* ivec(tex_gen_t* g, int n) {
    return types_vector(g->b->types, TYPE_INT, n);
}

static const type_t* gvec4(tex_gen_t* g) {
    return types_vector(g->b->types, g->s->elem->kind, 4);
}

static void sig_begin(tex_gen_t* g, const type_t* ret, uint32_t stages) {
    memset(&g->sig, 0, sizeof(g->sig));
    g->sig.fn = g->fn;
    g->sig.ret = ret;
    g->sig.stages = stages;
    g->sig.params[g->sig.num_params++] = g->s;
}

static void sig_param(tex_gen_t* g, const type_t* t, uint8_t flags) {
    SKCC_ASSERT(g->sig.num_params < BUILTIN_MAX_PARAMS);
    g->sig.flags[g->sig.num_params] = flags;
    g->sig.params[g->sig.num_params++] = t;
}

static void sig_end(tex_gen_t* g) {
    add_sig(g->b, g->out, &g->sig);
}

// signature with up to 4 more parameters (NULL ends the list),
// optionally a second form with a float bias in the fragment stage
static void tex_sig(tex_gen_t* g, const type_t* ret, bool bias, const type_t* p0, const type_t* p1, const type_t* p2, const type_t* p3, uint8_t const_mask) {
    const type_t* ps[4] = { p0, p1, p2, p3 };
    for (int form = 0; form < (bias ? 2 : 1); form++) {
        sig_begin(g, ret, form ? STAGE_BIT(STAGE_FS) : STAGE_ALL);
        for (int i = 0; (i < 4) && ps[i]; i++) {
            sig_param(g, ps[i], (const_mask & (1 << i)) ? BPARAM_CONST : 0);
        }
        if (form) {
            sig_param(g, fvec(g, 1), 0);
        }
        sig_end(g);
    }
}

static void gen_sampler_fn(tex_gen_t* g) {
    const type_t* s = g->s;
    const type_t* f1 = fvec(g, 1);
    const type_t* i1 = ivec(g, 1);
    bool shadow = s->shadow;
    bool cube = (s->dim == DIM_CUBE);
    bool rect = (s->dim == DIM_RECT);
    bool buffer = (s->dim == DIM_BUFFER);
    bool ms = s->ms;
    bool arrayed = s->arrayed;
    bool lod_ok = !rect && !buffer && !ms;
    const type_t* ret = shadow ? f1 : gvec4(g);
    // shadow coordinate: coordinates + reference, at least vec3
    const type_t* sp = (g->c + 1 <= 4) ? fvec(g, SKCC_MAX(g->c + 1, 3)) : 0;
    const type_t* pc = shadow ? sp : fvec(g, g->c);
    const type_t* off = ivec(g, g->sz);
    const type_t* grad = fvec(g, g->sz);
    bool proj_ok = !arrayed && !cube && !buffer && !ms;
    switch (g->fn) {
        case BI_TEXTURESIZE: {
            int n = buffer ? 1 : ((cube ? 2 : g->sz) + (arrayed ? 1 : 0));
            tex_sig(g, ivec(g, n), false, lod_ok ? i1 : 0, 0, 0, 0, 0);
            break;
        }
        case BI_TEXTUREQUERYLOD:
            if (lod_ok) {
                sig_begin(g, fvec(g, 2), STAGE_BIT(STAGE_FS));
                sig_param(g, fvec(g, g->sz), 0);
                sig_end(g);
            }
            break;
        case BI_TEXTUREQUERYLEVELS:
            if (lod_ok) {
                tex_sig(g, i1, false, 0, 0, 0, 0, 0);
            }
            break;
        case BI_TEXTURESAMPLES:
            if (ms) {
                tex_sig(g, i1, false, 0, 0, 0, 0, 0);
            }
            break;
        case BI_TEXTURE:
            if (buffer || ms) {
                break;
            }
            if (shadow && !sp) {
                tex_sig(g, ret, false, fvec(g, 4), f1, 0, 0, 0);    // samplerCubeArrayShadow
            } else {
                bool bias = !rect && !(shadow && arrayed && (s->dim == DIM_2D));
                tex_sig(g, ret, bias, pc, 0, 0, 0, 0);
            }
            break;
        case BI_TEXTUREPROJ:
        case BI_TEXTUREPROJOFFSET:
        case BI_TEXTUREPROJLOD:
        case BI_TEXTUREPROJLODOFFSET:
        case BI_TEXTUREPROJGRAD:
        case BI_TEXTUREPROJGRADOFFSET: {
            bool lod = (g->fn == BI_TEXTUREPROJLOD) || (g->fn == BI_TEXTUREPROJLODOFFSET);
            bool gr = (g->fn == BI_TEXTUREPROJGRAD) || (g->fn == BI_TEXTUREPROJGRADOFFSET);
            bool offset = (g->fn == BI_TEXTUREPROJOFFSET) || (g->fn == BI_TEXTUREPROJLODOFFSET) || (g->fn == BI_TEXTUREPROJGRADOFFSET);
            if (!proj_ok || (lod && rect)) {
                break;
            }
            // projective coordinate: vec(sz+1) and vec4, shadow only vec4
            int ns[2] = { 4, 4 };
            int num_ns = 1;
            if (!shadow && (g->sz + 1 != 4)) {
                ns[0] = g->sz + 1;
                num_ns = 2;
            }
            for (int ni = 0; ni < num_ns; ni++) {
                const type_t* p[4] = { fvec(g, ns[ni]), 0, 0, 0 };
                int k = 1;
                if (lod) {
                    p[k++] = f1;
                } else if (gr) {
                    p[k++] = grad;
                    p[k++] = grad;
                }
                uint8_t cm = 0;
                if (offset) {
                    cm = (uint8_t)(1 << k);
                    p[k++] = off;
                }
                tex_sig(g, ret, !lod && !gr && !rect, p[0], p[1], p[2], p[3], cm);
            }
            break;
        }
        case BI_TEXTURELOD:
        case BI_TEXTURELODOFFSET: {
            bool offset = (g->fn == BI_TEXTURELODOFFSET);
            if (!lod_ok || (offset && cube)) {
                break;
            }
            if (shadow && (cube || (arrayed && (s->dim == DIM_2D)))) {
                break;
            }
            tex_sig(g, ret, false, pc, f1, offset ? off : 0, 0, offset ? 4 : 0);
            break;
        }
        case BI_TEXTUREOFFSET:
            if (cube || buffer || ms) {
                break;
            }
            tex_sig(g, ret, !rect && !(shadow && arrayed && (s->dim == DIM_2D)), pc, off, 0, 0, 2);
            break;
        case BI_TEXELFETCH:
            if (cube || shadow) {
                break;
            }
            tex_sig(g, ret, false, ivec(g, g->c), (rect || buffer) ? 0 : i1, 0, 0, 0);
            break;
        case BI_TEXELFETCHOFFSET:
            if (cube || shadow || buffer || ms) {
                break;
            }
            if (rect) {
                tex_sig(g, ret, false, ivec(g, g->c), off, 0, 0, 2);
            } else {
                tex_sig(g, ret, false, ivec(g, g->c), i1, off, 0, 4);
            }
            break;
        case BI_TEXTUREGRAD:
        case BI_TEXTUREGRADOFFSET: {
            bool offset = (g->fn == BI_TEXTUREGRADOFFSET);
            if (buffer || ms || (offset && cube) || (shadow && !sp)) {
                break;
            }
            tex_sig(g, ret, false, pc, grad, grad, offset ? off : 0, offset ? 8 : 0);
            break;
        }
        case BI_TEXTUREGATHER:
        case BI_TEXTUREGATHEROFFSET:
        case BI_TEXTUREGATHEROFFSETS: {
            bool offset = (g->fn != BI_TEXTUREGATHER);
            bool gather_ok = (s->dim == DIM_2D) || rect || (!offset && cube);
            if (!gather_ok || ms) {
                break;
            }
            const type_t* p = fvec(g, g->c);
            const type_t* o = 0;
            uint8_t ocm = 0;
            if (g->fn == BI_TEXTUREGATHEROFFSET) {
                o = ivec(g, 2);
            } else if (g->fn == BI_TEXTUREGATHEROFFSETS) {
                o = types_array(g->b->types, ivec(g, 2), 4);
                ocm = 1;
            }
            if (shadow) {
                tex_sig(g, fvec(g, 4), false, p, f1, o, 0, (uint8_t)(ocm << 2));
            } else {
                tex_sig(g, ret, false, p, o, 0, 0, (uint8_t)(ocm << 1));
                tex_sig(g, ret, false, p, o ? o : i1, o ? i1 : 0, 0, o ? (uint8_t)((ocm << 1) | 4) : 2);
            }
            break;
        }
        default:
            break;
    }
}

static void gen_image_fn(tex_gen_t* g) {
    const type_t* s = g->s;
    const type_t* i1 = ivec(g, 1);
    bool cube = (s->dim == DIM_CUBE);
    int ic = cube ? 3 : g->c;
    const type_t* p = ivec(g, ic);
    const type_t* sample = s->ms ? i1 : 0;
    const type_t* data = types_scalar(g->b->types, s->elem->kind);
    switch (g->fn) {
        case BI_IMAGESIZE: {
            int n = (s->dim == DIM_BUFFER) ? 1 : ((cube ? 2 : g->sz) + (s->arrayed ? 1 : 0));
            tex_sig(g, ivec(g, n), false, 0, 0, 0, 0, 0);
            break;
        }
        case BI_IMAGESAMPLES:
            if (s->ms) {
                tex_sig(g, i1, false, 0, 0, 0, 0, 0);
            }
            break;
        case BI_IMAGELOAD:
            tex_sig(g, gvec4(g), false, p, sample, 0, 0, 0);
            break;
        case BI_IMAGESTORE:
            tex_sig(g, types_scalar(g->b->types, TYPE_VOID), false, p, sample ? sample : gvec4(g), sample ? gvec4(g) : 0, 0, 0);
            break;
        case BI_IMAGEATOMICCOMPSWAP:
            if (s->elem->kind != TYPE_FLOAT) {
                sig_begin(g, data, STAGE_ALL);
                sig_param(g, p, 0);
                if (sample) {
                    sig_param(g, sample, 0);
                }
                sig_param(g, data, 0);
                sig_param(g, data, 0);
                sig_end(g);
            }
            break;
        default:
            // imageAtomicAdd .. imageAtomicExchange, float only for exchange
            if ((s->elem->kind != TYPE_FLOAT) || (g->fn == BI_IMAGEATOMICEXCHANGE)) {
                tex_sig(g, data, false, p, sample ? sample : data, sample ? data : 0, 0, 0);
            }
            break;
    }
}

static bool is_sampler_fn(builtin_fn_t fn) {
    return (fn >= BI_TEXTURESIZE) && (fn <= BI_TEXTUREGATHEROFFSETS);
}

static bool is_image_fn(builtin_fn_t fn) {
    return (fn >= BI_IMAGESIZE) && (fn <= BI_IMAGEATOMICCOMPSWAP);
}

static void gen_opaque(builtins_t* b, builtin_fn_t fn, builtin_sig_arr_t* out) {
    types_t* ts = b->types;
    static const type_kind_t sampled[3] = { TYPE_FLOAT, TYPE_INT, TYPE_UINT };
    static const struct { type_dim_t dim; bool arrayed; bool ms; int sz; } dims[] = {
        { DIM_1D, false, false, 1 }, { DIM_2D, false, false, 2 }, { DIM_3D, false, false, 3 },
        { DIM_CUBE, false, false, 3 }, { DIM_RECT, false, false, 2 }, { DIM_1D, true, false, 1 },
        { DIM_2D, true, false, 2 }, { DIM_CUBE, true, false, 3 }, { DIM_BUFFER, false, false, 1 },
        { DIM_2D, false, true, 2 }, { DIM_2D, true, true, 2 },
    };
    tex_gen_t g;
    memset(&g, 0, sizeof(g));
    g.b = b;
    g.out = out;
    g.fn = fn;
    if (fn == BI_SUBPASSLOAD) {
        for (int k = 0; k < 3; k++) {
            for (int ms = 0; ms < 2; ms++) {
                g.s = types_opaque(ts, TYPE_SUBPASS, sampled[k], DIM_SUBPASS, false, ms != 0, false);
                sig_begin(&g, gvec4(&g), STAGE_BIT(STAGE_FS));
                if (ms) {
                    sig_param(&g, ivec(&g, 1), 0);
                }
                sig_end(&g);
            }
        }
        return;
    }
    for (int k = 0; k < 3; k++) {
        for (int d = 0; d < SKCC_COUNTOF(dims); d++) {
            for (int shadow = 0; shadow < 2; shadow++) {
                if (shadow && ((k != 0) || (dims[d].dim == DIM_3D) || (dims[d].dim == DIM_BUFFER) || dims[d].ms || is_image_fn(fn))) {
                    continue;
                }
                type_kind_t kind = is_image_fn(fn) ? TYPE_IMAGE : TYPE_SAMPLED;
                g.s = types_opaque(ts, kind, sampled[k], dims[d].dim, dims[d].arrayed, dims[d].ms, shadow != 0);
                g.sz = dims[d].sz;
                g.c = dims[d].sz + (dims[d].arrayed ? 1 : 0);
                if (kind == TYPE_IMAGE) {
                    gen_image_fn(&g);
                } else {
                    gen_sampler_fn(&g);
                }
            }
        }
    }
}

// --- public functions ---

void builtins_init(builtins_t* b, arena_t* a, types_t* ts) {
    memset(b, 0, sizeof(*b));
    b->arena = a;
    b->types = ts;
}

const builtin_sig_arr_t* builtins_lookup(builtins_t* b, str_t name) {
    for (int i = 0; i < b->cache.len; i++) {
        if (str_eq(b->cache.items[i].name, name)) {
            return &b->cache.items[i].sigs;
        }
    }
    builtin_fn_t fn = builtins_fn_by_name(name);
    if (fn == BI_NONE) {
        return 0;
    }
    builtin_cache_t c;
    memset(&c, 0, sizeof(c));
    c.name = name;
    if (is_sampler_fn(fn) || is_image_fn(fn) || (fn == BI_SUBPASSLOAD)) {
        gen_opaque(b, fn, &c.sigs);
    } else {
        lookup_protos(b, name, fn, &c.sigs);
    }
    SKCC_ASSERT(c.sigs.len > 0);
    arr_push(b->arena, &b->cache, c);
    return &arr_last(&b->cache).sigs;
}

void builtins_put_sig(strbuf_t* sb, const builtin_sig_t* sig) {
    types_put_name(sb, sig->ret);
    sb_printf(sb, " %s(", builtins_fn_name(sig->fn));
    for (int i = 0; i < sig->num_params; i++) {
        sb_puts(sb, (i > 0) ? ", " : "");
        if (sig->flags[i] & BPARAM_OUT) {
            sb_puts(sb, "out ");
        } else if (sig->flags[i] & BPARAM_INOUT) {
            sb_puts(sb, "inout ");
        } else if (sig->flags[i] & BPARAM_CONST) {
            sb_puts(sb, "const ");
        }
        types_put_name(sb, sig->params[i]);
    }
    sb_putc(sb, ')');
}

// --- built-in variables and constants ---

typedef struct {
    const char* name;
    uint32_t stages;
    builtin_var_kind_t kind;
    const char* type;       // type name; "[]" suffix: unsized array, "[1]": array of 1
} var_desc_t;

#define VS_ STAGE_BIT(STAGE_VS)
#define FS_ STAGE_BIT(STAGE_FS)
#define CS_ STAGE_BIT(STAGE_CS)

static const var_desc_t var_descs[] = {
    { "gl_VertexIndex", VS_, BVAR_IN, "int" },
    { "gl_InstanceIndex", VS_, BVAR_IN, "int" },
    { "gl_Position", VS_, BVAR_OUT, "vec4" },
    { "gl_PointSize", VS_, BVAR_OUT, "float" },
    { "gl_ClipDistance", VS_, BVAR_OUT, "float[]" },
    { "gl_CullDistance", VS_, BVAR_OUT, "float[]" },
    { "gl_FragCoord", FS_, BVAR_IN, "vec4" },
    { "gl_FrontFacing", FS_, BVAR_IN, "bool" },
    { "gl_ClipDistance", FS_, BVAR_IN, "float[]" },
    { "gl_CullDistance", FS_, BVAR_IN, "float[]" },
    { "gl_PointCoord", FS_, BVAR_IN, "vec2" },
    { "gl_PrimitiveID", FS_, BVAR_IN, "int" },
    { "gl_SampleID", FS_, BVAR_IN, "int" },
    { "gl_SamplePosition", FS_, BVAR_IN, "vec2" },
    { "gl_SampleMaskIn", FS_, BVAR_IN, "int[1]" },
    { "gl_Layer", FS_, BVAR_IN, "int" },
    { "gl_ViewportIndex", FS_, BVAR_IN, "int" },
    { "gl_HelperInvocation", FS_, BVAR_IN, "bool" },
    { "gl_FragDepth", FS_, BVAR_OUT, "float" },
    { "gl_SampleMask", FS_, BVAR_OUT, "int[1]" },
    { "gl_NumWorkGroups", CS_, BVAR_IN, "uvec3" },
    { "gl_WorkGroupID", CS_, BVAR_IN, "uvec3" },
    { "gl_LocalInvocationID", CS_, BVAR_IN, "uvec3" },
    { "gl_GlobalInvocationID", CS_, BVAR_IN, "uvec3" },
    { "gl_LocalInvocationIndex", CS_, BVAR_IN, "uint" },
    { "gl_WorkGroupSize", CS_, BVAR_CONST, "uvec3" },
};

// built-in constants, values as glslang's default resource limits
static const struct { const char* name; int value; } int_consts[] = {
    { "gl_MaxVertexAttribs", 64 }, { "gl_MaxVertexUniformVectors", 128 },
    { "gl_MaxVertexUniformComponents", 4096 }, { "gl_MaxVertexOutputComponents", 64 },
    { "gl_MaxVaryingComponents", 60 }, { "gl_MaxVaryingVectors", 8 }, { "gl_MaxVaryingFloats", 64 },
    { "gl_MaxVertexTextureImageUnits", 32 }, { "gl_MaxCombinedTextureImageUnits", 80 },
    { "gl_MaxTextureImageUnits", 32 }, { "gl_MaxFragmentInputComponents", 128 },
    { "gl_MaxFragmentUniformVectors", 16 }, { "gl_MaxFragmentUniformComponents", 4096 },
    { "gl_MaxDrawBuffers", 32 }, { "gl_MaxClipDistances", 8 }, { "gl_MaxCullDistances", 8 },
    { "gl_MaxCombinedClipAndCullDistances", 8 }, { "gl_MaxSamples", 4 },
    { "gl_MinProgramTexelOffset", -8 }, { "gl_MaxProgramTexelOffset", 7 },
    { "gl_MaxImageUnits", 8 }, { "gl_MaxVertexImageUniforms", 0 }, { "gl_MaxFragmentImageUniforms", 8 },
    { "gl_MaxComputeImageUniforms", 8 }, { "gl_MaxCombinedImageUniforms", 8 },
    { "gl_MaxCombinedShaderOutputResources", 8 }, { "gl_MaxImageSamples", 0 },
    { "gl_MaxCombinedImageUnitsAndFragmentOutputs", 8 },
    { "gl_MaxComputeUniformComponents", 1024 }, { "gl_MaxComputeTextureImageUnits", 16 },
    { "gl_MaxComputeAtomicCounters", 8 }, { "gl_MaxComputeAtomicCounterBuffers", 1 },
    { "gl_MaxViewports", 16 }, { "gl_MaxTransformFeedbackBuffers", 4 },
    { "gl_MaxTransformFeedbackInterleavedComponents", 64 },
    { "gl_MaxVertexAtomicCounters", 0 }, { "gl_MaxFragmentAtomicCounters", 8 },
    { "gl_MaxCombinedAtomicCounters", 8 }, { "gl_MaxAtomicCounterBindings", 1 },
    { "gl_MaxVertexAtomicCounterBuffers", 0 }, { "gl_MaxFragmentAtomicCounterBuffers", 1 },
    { "gl_MaxCombinedAtomicCounterBuffers", 1 }, { "gl_MaxAtomicCounterBufferSize", 16384 },
    { "gl_MaxGeometryInputComponents", 64 }, { "gl_MaxGeometryOutputComponents", 128 },
    { "gl_MaxGeometryImageUniforms", 0 }, { "gl_MaxGeometryTextureImageUnits", 16 },
    { "gl_MaxGeometryOutputVertices", 256 }, { "gl_MaxGeometryTotalOutputComponents", 1024 },
    { "gl_MaxGeometryUniformComponents", 1024 }, { "gl_MaxGeometryVaryingComponents", 64 },
    { "gl_MaxGeometryAtomicCounters", 0 }, { "gl_MaxGeometryAtomicCounterBuffers", 0 },
    { "gl_MaxTessControlInputComponents", 128 }, { "gl_MaxTessControlOutputComponents", 128 },
    { "gl_MaxTessControlTextureImageUnits", 16 }, { "gl_MaxTessControlUniformComponents", 1024 },
    { "gl_MaxTessControlTotalOutputComponents", 4096 }, { "gl_MaxTessEvaluationInputComponents", 128 },
    { "gl_MaxTessEvaluationOutputComponents", 128 }, { "gl_MaxTessEvaluationTextureImageUnits", 16 },
    { "gl_MaxTessEvaluationUniformComponents", 1024 }, { "gl_MaxTessPatchComponents", 120 },
    { "gl_MaxPatchVertices", 32 }, { "gl_MaxTessGenLevel", 64 },
    { "gl_MaxTessControlImageUniforms", 0 }, { "gl_MaxTessEvaluationImageUniforms", 0 },
    { "gl_MaxTessControlAtomicCounters", 0 }, { "gl_MaxTessEvaluationAtomicCounters", 0 },
    { "gl_MaxTessControlAtomicCounterBuffers", 0 }, { "gl_MaxTessEvaluationAtomicCounterBuffers", 0 },
};

static const type_t* var_type(builtins_t* b, const char* desc) {
    str_t s = str_from_cstr(desc);
    int br = str_find_char(s, '[');
    if (br < 0) {
        return types_from_name(b->types, s);
    }
    const type_t* elem = types_from_name(b->types, str_sub(s, 0, br));
    return types_array(b->types, elem, (s.ptr[br + 1] == ']') ? 0 : (s.ptr[br + 1] - '0'));
}

bool builtins_find_var(builtins_t* b, str_t name, stage_t stage, builtin_var_t* out) {
    memset(out, 0, sizeof(*out));
    if (!str_starts_with(name, STR("gl_"))) {
        return false;
    }
    for (int i = 0; i < SKCC_COUNTOF(var_descs); i++) {
        const var_desc_t* d = &var_descs[i];
        if ((d->stages & STAGE_BIT(stage)) && str_eq_cstr(name, d->name)) {
            out->name = name;
            out->kind = d->kind;
            out->type = var_type(b, d->type);
            if (d->kind == BVAR_CONST) {
                const_val_t* c = types_new_const(b->arena, out->type);
                for (int k = 0; k < c->count; k++) {
                    c->v[k].u = 1;
                }
                out->value = c;
            }
            return true;
        }
    }
    const type_t* ivec3 = types_vector(b->types, TYPE_INT, 3);
    if (str_eq_cstr(name, "gl_MaxComputeWorkGroupCount") || str_eq_cstr(name, "gl_MaxComputeWorkGroupSize")) {
        bool count = str_eq_cstr(name, "gl_MaxComputeWorkGroupCount");
        const_val_t* c = types_new_const(b->arena, ivec3);
        c->v[0].i = count ? 65535 : 1024;
        c->v[1].i = count ? 65535 : 1024;
        c->v[2].i = count ? 65535 : 64;
        out->name = name;
        out->kind = BVAR_CONST;
        out->type = ivec3;
        out->value = c;
        return true;
    }
    for (int i = 0; i < SKCC_COUNTOF(int_consts); i++) {
        if (str_eq_cstr(name, int_consts[i].name)) {
            const_val_t* c = types_new_const(b->arena, types_scalar(b->types, TYPE_INT));
            c->v[0].i = int_consts[i].value;
            out->name = name;
            out->kind = BVAR_CONST;
            out->type = c->type;
            out->value = c;
            return true;
        }
    }
    return false;
}
