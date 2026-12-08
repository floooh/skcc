// LLM maintained
#include "opt/dce.h"
#include <string.h>

typedef struct {
    spv_module_t* m;
    arena_t* a;
    spv_func_t* entry;
    bool changed;
} dce_t;

static spv_func_t* find_func(const spv_module_t* m, uint32_t id) {
    for (spv_func_t* f = m->first_func; f; f = f->next) {
        if (f->def->id == id) {
            return f;
        }
    }
    return 0;
}

// operand id indices of an instruction (arena memory for long ones)
static int ids_of(dce_t* c, const spv_inst_t* i, int* buf, int** out) {
    *out = (i->num_ops <= 64) ? buf : ARENA_NEW_N(c->a, int, i->num_ops);
    return spv_id_operands(i, *out);
}

static void undefine(dce_t* c, const spv_inst_t* i) {
    if (i->id && (i->id < (uint32_t)c->m->defs.len) && (c->m->defs.items[i->id] == i)) {
        c->m->defs.items[i->id] = 0;
    }
}

static void remove_inst(dce_t* c, spv_list_t* l, spv_inst_t* i) {
    undefine(c, i);
    spv_list_remove(l, i);
    c->changed = true;
}

// --- functions ---

static void remove_func(dce_t* c, spv_func_t* f) {
    undefine(c, f->def);
    for (spv_inst_t* p = f->params.first; p; p = p->next) {
        undefine(c, p);
    }
    for (spv_block_t* b = f->first; b; b = b->next) {
        for (spv_inst_t* i = b->insts.first; i; i = i->next) {
            undefine(c, i);
        }
    }
    if (f->prev) {
        f->prev->next = f->next;
    } else {
        c->m->first_func = f->next;
    }
    if (f->next) {
        f->next->prev = f->prev;
    } else {
        c->m->last_func = f->prev;
    }
    c->changed = true;
}

static void mark_called(dce_t* c, spv_func_t* f, bool* live, int num) {
    int n = 0;
    for (spv_func_t* g = c->m->first_func; g; g = g->next, n++) {
        if (g == f) {
            if (live[n]) {
                return;
            }
            live[n] = true;
            break;
        }
    }
    for (spv_block_t* b = f->first; b; b = b->next) {
        for (spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (i->op == SPV_OP_FUNCTION_CALL) {
                spv_func_t* g = find_func(c->m, i->ops[0]);
                if (g) {
                    mark_called(c, g, live, num);
                }
            }
        }
    }
}

static void dead_functions(dce_t* c) {
    int num = 0;
    for (spv_func_t* f = c->m->first_func; f; f = f->next) {
        num++;
    }
    bool* live = ARENA_NEW_N(c->a, bool, SKCC_MAX(num, 1));
    memset(live, 0, (size_t)SKCC_MAX(num, 1));
    mark_called(c, c->entry, live, num);
    int n = 0;
    for (spv_func_t* f = c->m->first_func; f;) {
        spv_func_t* next = f->next;
        if (!live[n]) {
            remove_func(c, f);
        }
        f = next;
        n++;
    }
}

// --- blocks ---

static spv_block_t* find_block(spv_func_t* f, uint32_t label) {
    for (spv_block_t* b = f->first; b; b = b->next) {
        if (b->label == label) {
            return b;
        }
    }
    return 0;
}

static void set_only(dce_t* c, spv_block_t* b, uint16_t op, const uint32_t* ops, int num_ops) {
    for (spv_inst_t* i = b->insts.first; i;) {
        spv_inst_t* next = i->next;
        undefine(c, i);
        i = next;
    }
    memset(&b->insts, 0, sizeof(b->insts));
    spv_list_append(&b->insts, spv_new_inst(c->m, op, 0, 0, ops, num_ops));
}

static void dead_blocks(dce_t* c, spv_func_t* f) {
    int num = 0;
    for (spv_block_t* b = f->first; b; b = b->next) {
        num++;
    }
    // reachable blocks (worklist over labels)
    spv_block_t** stack = ARENA_NEW_N(c->a, spv_block_t*, num);
    uint32_t bound = c->m->bound;
    uint8_t* state = ARENA_NEW_N(c->a, uint8_t, bound);   // 1 reachable, 2 merge, 3 continue (of a reachable header)
    uint32_t* cont_header = ARENA_NEW_N(c->a, uint32_t, bound);
    memset(state, 0, bound);
    SKCC_ASSERT(f->first);
    int sp = 0;
    stack[sp++] = f->first;
    state[f->first->label] = 1;
    while (sp > 0) {
        spv_block_t* b = stack[--sp];
        const spv_inst_t* t = spv_block_terminator(b);
        if (!t) {
            continue;
        }
        // branch targets: OpBranch ops[0], OpBranchConditional ops[1..2], OpSwitch ops[1, 3, 5, ...]
        int first = 0, step = 1, end = 0;
        if (t->op == SPV_OP_BRANCH) {
            end = 1;
        } else if (t->op == SPV_OP_BRANCH_CONDITIONAL) {
            first = 1;
            end = 3;
        } else if (t->op == SPV_OP_SWITCH) {
            first = 1;
            step = 2;
            end = t->num_ops;
        }
        for (int k = first; k < end; k += step) {
            uint32_t target = t->ops[k];
            if (state[target] != 1) {
                state[target] = 1;
                spv_block_t* s = find_block(f, target);
                SKCC_ASSERT(s);
                stack[sp++] = s;
            }
        }
    }
    // merge and continue targets of reachable headers stay
    for (spv_block_t* b = f->first; b; b = b->next) {
        if (state[b->label] != 1) {
            continue;
        }
        const spv_inst_t* t = spv_block_terminator(b);
        const spv_inst_t* mi = t ? t->prev : 0;
        if (mi && ((mi->op == SPV_OP_LOOP_MERGE) || (mi->op == SPV_OP_SELECTION_MERGE))) {
            if (state[mi->ops[0]] == 0) {
                state[mi->ops[0]] = 2;
            }
            if ((mi->op == SPV_OP_LOOP_MERGE) && (state[mi->ops[1]] == 0)) {
                state[mi->ops[1]] = 3;
                cont_header[mi->ops[1]] = b->label;
            }
        }
    }
    for (spv_block_t* b = f->first; b;) {
        spv_block_t* next = b->next;
        uint8_t s = state[b->label];
        if (s == 0) {
            for (spv_inst_t* i = b->insts.first; i; i = i->next) {
                undefine(c, i);
            }
            if (b->prev) {
                b->prev->next = b->next;
            } else {
                f->first = b->next;
            }
            if (b->next) {
                b->next->prev = b->prev;
            } else {
                f->last = b->prev;
            }
            c->changed = true;
        } else if (s == 2) {
            const spv_inst_t* t = spv_block_terminator(b);
            if (!t || (t->op != SPV_OP_UNREACHABLE) || (t != b->insts.first)) {
                set_only(c, b, SPV_OP_UNREACHABLE, 0, 0);
                c->changed = true;
            }
        } else if (s == 3) {
            const spv_inst_t* t = spv_block_terminator(b);
            if (!t || (t->op != SPV_OP_BRANCH) || (t != b->insts.first)) {
                set_only(c, b, SPV_OP_BRANCH, &cont_header[b->label], 1);
                c->changed = true;
            }
        }
        b = next;
    }
}

// --- instructions ---

static bool has_side_effects(const spv_inst_t* i) {
    switch (i->op) {
        case SPV_OP_FUNCTION_CALL:
        case SPV_OP_VARIABLE:
        case SPV_OP_ATOMIC_EXCHANGE:
        case SPV_OP_ATOMIC_COMPARE_EXCHANGE:
        case SPV_OP_ATOMIC_I_ADD:
        case SPV_OP_ATOMIC_S_MIN:
        case SPV_OP_ATOMIC_U_MIN:
        case SPV_OP_ATOMIC_S_MAX:
        case SPV_OP_ATOMIC_U_MAX:
        case SPV_OP_ATOMIC_AND:
        case SPV_OP_ATOMIC_OR:
        case SPV_OP_ATOMIC_XOR:
            return true;
        default:
            return (i->id == 0);
    }
}

// use counts of all ids (operands and result types, not names or decorations)
static int* count_uses(dce_t* c) {
    spv_module_t* m = c->m;
    int* uses = ARENA_NEW_N(c->a, int, m->bound);
    memset(uses, 0, sizeof(int) * m->bound);
    int buf[64];
    int* ix;
    for (int s = SPV_SEC_ENTRY_POINT; s < SPV_SEC_NUM; s++) {
        if ((s == SPV_SEC_DEBUG) || (s == SPV_SEC_ANNOTATION)) {
            continue;
        }
        for (const spv_inst_t* i = m->sections[s].first; i; i = i->next) {
            int n = ids_of(c, i, buf, &ix);
            for (int k = 0; k < n; k++) {
                uses[i->ops[ix[k]]]++;
            }
            if (i->type) {
                uses[i->type]++;
            }
        }
    }
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        uses[f->def->type]++;
        uses[f->def->ops[1]]++;
        for (const spv_inst_t* p = f->params.first; p; p = p->next) {
            uses[p->type]++;
        }
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                int n = ids_of(c, i, buf, &ix);
                for (int k = 0; k < n; k++) {
                    uses[i->ops[ix[k]]]++;
                }
                if (i->type) {
                    uses[i->type]++;
                }
            }
        }
    }
    return uses;
}

static void dead_insts(dce_t* c) {
    int* uses = count_uses(c);
    int buf[64];
    int* ix;
    for (bool again = true; again;) {
        again = false;
        for (spv_func_t* f = c->m->first_func; f; f = f->next) {
            for (spv_block_t* b = f->first; b; b = b->next) {
                for (spv_inst_t* i = b->insts.last; i;) {
                    spv_inst_t* prev = i->prev;
                    if (i->id && (uses[i->id] == 0) && !has_side_effects(i)) {
                        int n = ids_of(c, i, buf, &ix);
                        for (int k = 0; k < n; k++) {
                            uses[i->ops[ix[k]]]--;
                        }
                        uses[i->type]--;
                        remove_inst(c, &b->insts, i);
                        again = true;
                    }
                    i = prev;
                }
            }
        }
    }
}

// --- variables that are only written ---

static void dead_vars(dce_t* c, spv_func_t* f) {
    uint32_t bound = c->m->bound;
    uint32_t* root = ARENA_NEW_N(c->a, uint32_t, bound);    // Function variable of a pointer, 0: none
    bool* read = ARENA_NEW_N(c->a, bool, bound);
    memset(root, 0, sizeof(uint32_t) * bound);
    memset(read, 0, bound);
    bool any = false;
    for (spv_inst_t* i = f->first->insts.first; i && (i->op == SPV_OP_VARIABLE); i = i->next) {
        root[i->id] = i->id;
        any = true;
    }
    if (!any) {
        return;
    }
    int buf[64];
    int* ix;
    for (spv_block_t* b = f->first; b; b = b->next) {
        for (spv_inst_t* i = b->insts.first; i; i = i->next) {
            if ((i->op == SPV_OP_ACCESS_CHAIN) && root[i->ops[0]]) {
                root[i->id] = root[i->ops[0]];
            }
        }
    }
    for (spv_block_t* b = f->first; b; b = b->next) {
        for (spv_inst_t* i = b->insts.first; i; i = i->next) {
            int n = ids_of(c, i, buf, &ix);
            for (int k = 0; k < n; k++) {
                uint32_t r = root[i->ops[ix[k]]];
                bool write = ((i->op == SPV_OP_STORE) || (i->op == SPV_OP_ACCESS_CHAIN)) && (ix[k] == 0);
                if (r && !write) {
                    read[r] = true;
                }
            }
        }
    }
    for (spv_block_t* b = f->first; b; b = b->next) {
        for (spv_inst_t* i = b->insts.first; i;) {
            spv_inst_t* next = i->next;
            uint32_t r = 0;
            if ((i->op == SPV_OP_VARIABLE) || (i->op == SPV_OP_ACCESS_CHAIN)) {
                r = root[i->id];
            } else if (i->op == SPV_OP_STORE) {
                r = root[i->ops[0]];
            }
            if (r && !read[r]) {
                remove_inst(c, &b->insts, i);
            }
            i = next;
        }
    }
}

// --- globals, names, decorations ---

static void mark(dce_t* c, bool* live, uint32_t id) {
    if ((id == 0) || (id >= c->m->bound) || live[id]) {
        return;
    }
    live[id] = true;
    const spv_inst_t* d = spv_def(c->m, id);
    if (!d) {
        return;
    }
    int buf[64];
    int* ix;
    if (d->type) {
        mark(c, live, d->type);
    }
    if (d->op == SPV_OP_FUNCTION) {
        mark(c, live, d->ops[1]);
        return;
    }
    // function bodies are roots: follow only global definitions
    bool global = ((d->op >= SPV_OP_TYPE_VOID) && (d->op <= SPV_OP_TYPE_FUNCTION)) ||
                  ((d->op >= SPV_OP_CONSTANT_TRUE) && (d->op <= SPV_OP_SPEC_CONSTANT_COMPOSITE)) ||
                  (d->op == SPV_OP_VARIABLE) || (d->op == SPV_OP_UNDEF);
    if (!global) {
        return;
    }
    int n = ids_of(c, d, buf, &ix);
    for (int k = 0; k < n; k++) {
        mark(c, live, d->ops[ix[k]]);
    }
}

static void dead_globals(dce_t* c) {
    spv_module_t* m = c->m;
    bool* live = ARENA_NEW_N(c->a, bool, m->bound);
    memset(live, 0, m->bound);
    int buf[64];
    int* ix;
    for (int s = SPV_SEC_ENTRY_POINT; s <= SPV_SEC_EXECUTION_MODE; s++) {
        for (const spv_inst_t* i = m->sections[s].first; i; i = i->next) {
            int n = ids_of(c, i, buf, &ix);
            for (int k = 0; k < n; k++) {
                mark(c, live, i->ops[ix[k]]);
            }
        }
    }
    // built-in constants (gl_WorkGroupSize) stay
    for (const spv_inst_t* i = m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_DECORATE) && (i->ops[1] == SPV_DECO_BUILT_IN)) {
            const spv_inst_t* d = spv_def(m, i->ops[0]);
            if (d && (d->op != SPV_OP_VARIABLE)) {
                mark(c, live, i->ops[0]);
            }
        }
    }
    for (const spv_func_t* f = m->first_func; f; f = f->next) {
        mark(c, live, f->def->id);
        mark(c, live, f->def->type);
        for (const spv_inst_t* p = f->params.first; p; p = p->next) {
            mark(c, live, p->type);
        }
        for (const spv_block_t* b = f->first; b; b = b->next) {
            for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
                if (i->type) {
                    mark(c, live, i->type);
                }
                int n = ids_of(c, i, buf, &ix);
                for (int k = 0; k < n; k++) {
                    mark(c, live, i->ops[ix[k]]);
                }
            }
        }
    }
    spv_list_t* g = &m->sections[SPV_SEC_GLOBALS];
    for (spv_inst_t* i = g->first; i;) {
        spv_inst_t* next = i->next;
        if (i->id && !live[i->id]) {
            remove_inst(c, g, i);
        }
        i = next;
    }
    // names and decorations of ids that are gone
    for (int s = SPV_SEC_DEBUG; s <= SPV_SEC_ANNOTATION; s++) {
        spv_list_t* l = &m->sections[s];
        for (spv_inst_t* i = l->first; i;) {
            spv_inst_t* next = i->next;
            bool targeted = (i->op == SPV_OP_NAME) || (i->op == SPV_OP_MEMBER_NAME) || (i->op == SPV_OP_DECORATE) || (i->op == SPV_OP_MEMBER_DECORATE);
            if (targeted && !spv_def(m, i->ops[0])) {
                remove_inst(c, l, i);
            }
            i = next;
        }
    }
}

bool dce_run(spv_module_t* m) {
    const spv_inst_t* ep = m->sections[SPV_SEC_ENTRY_POINT].first;
    dce_t c;
    memset(&c, 0, sizeof(c));
    c.m = m;
    c.a = m->arena;
    c.entry = ep ? find_func(m, ep->ops[1]) : 0;
    if (!c.entry) {
        return false;
    }
    dead_functions(&c);
    for (spv_func_t* f = m->first_func; f; f = f->next) {
        dead_blocks(&c, f);
        dead_vars(&c, f);
    }
    dead_insts(&c);
    dead_globals(&c);
    return c.changed;
}
