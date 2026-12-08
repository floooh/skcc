// LLM maintained
// shared parts of the output writers.
#include "out/out.h"

str_t out_prefix(arena_t* a, const out_desc_t* desc) {
    // --module wins over the @module tag (as sokol-shdc)
    str_t mod = (desc->module.len > 0) ? desc->module : desc->inp->module;
    return (mod.len > 0) ? str_fmt(a, "%.*s_", STR_ARG(mod)) : STR("");
}
