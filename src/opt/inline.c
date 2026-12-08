// LLM maintained
#include "opt/inline.h"
#include <string.h>

typedef struct {
    spv_module_t* m;
    arena_t* a;
    spv_func_t* caller;
    // callee analysis, indices into blocks[]
    const spv_func_t* callee;
    const spv_block_t** blocks;
    int num_blocks;
    int* idom;                  // -1: entry or unreachable
    int* depth;                 // dominator tree depth, -1: unreachable
    int* succ_start;            // successors of block i: succ[succ_start[i] .. succ_start[i+1]]
    int* succ;
    int* merge_of;              // merge block index of a header, -1: no header
    bool* breakable;            // header of a loop or switch
    int* parent;                // enclosing construct of a header, -1: none, -2: not known yet
    uint32_t* map;              // callee id -> caller id (0: not mapped)
    uint32_t map_len;
} il_t;

// --- helpers ---

static spv_func_t* find_func(const spv_module_t* m, uint32_t id) {
    for (spv_func_t* f = m->first_func; f; f = f->next) {
        if (f->def->id == id) {
            return f;
        }
    }
    return 0;
}

static spv_block_t* new_block(spv_module_t* m, uint32_t label) {
    spv_block_t* b = ARENA_NEW(m->arena, spv_block_t);
    memset(b, 0, sizeof(*b));
    b->label = label;
    return b;
}

static void insert_block_after(spv_func_t* f, spv_block_t* after, spv_block_t* b) {
    b->prev = after;
    b->next = after->next;
    if (after->next) {
        after->next->prev = b;
    } else {
        f->last = b;
    }
    after->next = b;
}

static void append(spv_module_t* m, spv_block_t* b, uint16_t op, uint32_t type, uint32_t id, const uint32_t* ops, int num_ops) {
    spv_list_append(&b->insts, spv_new_inst(m, op, type, id, ops, num_ops));
}

static uint32_t map_id(const il_t* c, uint32_t id) {
    return ((id < c->map_len) && c->map[id]) ? c->map[id] : id;
}

static spv_inst_t* clone_inst(il_t* c, const spv_inst_t* i) {
    spv_inst_t* n = spv_new_inst(c->m, i->op, i->type, map_id(c, i->id), i->ops, i->num_ops);
    int idx[64];
    int* ix = (i->num_ops <= 64) ? idx : ARENA_NEW_N(c->a, int, i->num_ops);
    int num = spv_id_operands(i, ix);
    for (int k = 0; k < num; k++) {
        n->ops[ix[k]] = map_id(c, n->ops[ix[k]]);
    }
    return n;
}

// replaces id 'from' with 'to' in all operands of a function
static void replace_uses(spv_func_t* f, arena_t* a, uint32_t from, uint32_t to) {
    int idx[64];
    for (spv_block_t* b = f->first; b; b = b->next) {
        for (spv_inst_t* i = b->insts.first; i; i = i->next) {
            int* ix = (i->num_ops <= 64) ? idx : ARENA_NEW_N(a, int, i->num_ops);
            int num = spv_id_operands(i, ix);
            for (int k = 0; k < num; k++) {
                if (i->ops[ix[k]] == from) {
                    i->ops[ix[k]] = to;
                }
            }
        }
    }
}

// Function variable in the first block of the caller (after its variables)
static void add_var(il_t* c, uint32_t ptr_type, uint32_t id) {
    uint32_t sc = SPV_SC_FUNCTION;
    spv_inst_t* v = spv_new_inst(c->m, SPV_OP_VARIABLE, ptr_type, id, &sc, 1);
    spv_block_t* first = c->caller->first;
    spv_inst_t* at = first->insts.first;
    while (at && (at->op == SPV_OP_VARIABLE)) {
        at = at->next;
    }
    if (at) {
        spv_list_insert_before(&first->insts, at, v);
    } else {
        spv_list_append(&first->insts, v);
    }
}

static uint32_t new_var(il_t* c, uint32_t type) {
    uint32_t id = spv_new_id(c->m);
    add_var(c, spv_type_pointer(c->m, SPV_SC_FUNCTION, type), id);
    return id;
}

// --- callee analysis ---

static int block_index(const il_t* c, uint32_t label) {
    for (int i = 0; i < c->num_blocks; i++) {
        if (c->blocks[i]->label == label) {
            return i;
        }
    }
    return -1;
}

// successors of all blocks (exact sizes) and the merge block of each header
static void cfg(il_t* c) {
    int n = c->num_blocks;
    c->succ_start = ARENA_NEW_N(c->a, int, n + 1);
    c->merge_of = ARENA_NEW_N(c->a, int, n);
    c->breakable = ARENA_NEW_N(c->a, bool, n);
    c->parent = ARENA_NEW_N(c->a, int, n);
    int total = 0;
    for (int i = 0; i < n; i++) {
        const spv_inst_t* t = spv_block_terminator(c->blocks[i]);
        c->succ_start[i] = total;
        if (t && (t->op == SPV_OP_BRANCH)) {
            total += 1;
        } else if (t && (t->op == SPV_OP_BRANCH_CONDITIONAL)) {
            total += 2;
        } else if (t && (t->op == SPV_OP_SWITCH)) {
            total += t->num_ops / 2;
        }
    }
    c->succ_start[n] = total;
    c->succ = ARENA_NEW_N(c->a, int, SKCC_MAX(total, 1));
    for (int i = 0; i < n; i++) {
        const spv_inst_t* t = spv_block_terminator(c->blocks[i]);
        int k = c->succ_start[i];
        if (t && (t->op == SPV_OP_BRANCH)) {
            c->succ[k++] = block_index(c, t->ops[0]);
        } else if (t && (t->op == SPV_OP_BRANCH_CONDITIONAL)) {
            c->succ[k++] = block_index(c, t->ops[1]);
            c->succ[k++] = block_index(c, t->ops[2]);
        } else if (t && (t->op == SPV_OP_SWITCH)) {
            for (int q = 1; q < t->num_ops; q += 2) {
                c->succ[k++] = block_index(c, t->ops[q]);
            }
        }
        const spv_inst_t* mi = t ? t->prev : 0;
        c->merge_of[i] = -1;
        c->breakable[i] = false;
        c->parent[i] = -2;
        if (mi && ((mi->op == SPV_OP_LOOP_MERGE) || (mi->op == SPV_OP_SELECTION_MERGE))) {
            c->merge_of[i] = block_index(c, mi->ops[0]);
            c->breakable[i] = (mi->op == SPV_OP_LOOP_MERGE) || (t->op == SPV_OP_SWITCH);
        }
    }
}

static int intersect(const il_t* c, const int* order, int a, int b) {
    while (a != b) {
        while (order[a] > order[b]) {
            a = c->idom[a];
        }
        while (order[b] > order[a]) {
            b = c->idom[b];
        }
    }
    return a;
}

// immediate dominators (Cooper, Harvey, Kennedy) and tree depths
static void dominators(il_t* c) {
    int n = c->num_blocks;
    cfg(c);
    int num_edges = c->succ_start[n];
    c->idom = ARENA_NEW_N(c->a, int, n);
    c->depth = ARENA_NEW_N(c->a, int, n);
    int* order = ARENA_NEW_N(c->a, int, n);     // reverse postorder index
    int* rpo = ARENA_NEW_N(c->a, int, n);
    int* stack = ARENA_NEW_N(c->a, int, n);
    int* next = ARENA_NEW_N(c->a, int, n);
    bool* seen = ARENA_NEW_N(c->a, bool, n);
    // predecessor lists
    int* pred_start = ARENA_NEW_N(c->a, int, n + 1);
    int* pred_fill = ARENA_NEW_N(c->a, int, n);
    int* pred = ARENA_NEW_N(c->a, int, SKCC_MAX(num_edges, 1));
    for (int i = 0; i <= n; i++) {
        pred_start[i] = 0;
    }
    for (int i = 0; i < num_edges; i++) {
        if (c->succ[i] >= 0) {
            pred_start[c->succ[i] + 1]++;
        }
    }
    for (int i = 0; i < n; i++) {
        pred_start[i + 1] += pred_start[i];
        pred_fill[i] = pred_start[i];
    }
    for (int b = 0; b < n; b++) {
        for (int k = c->succ_start[b]; k < c->succ_start[b + 1]; k++) {
            if (c->succ[k] >= 0) {
                pred[pred_fill[c->succ[k]]++] = b;
            }
        }
    }
    for (int i = 0; i < n; i++) {
        c->idom[i] = -1;
        c->depth[i] = -1;
        order[i] = -1;
        seen[i] = false;
        next[i] = c->succ_start[i];
    }
    // iterative DFS for the postorder
    int sp = 0, num_post = 0;
    stack[sp++] = 0;
    seen[0] = true;
    while (sp > 0) {
        int b = stack[sp - 1];
        if (next[b] < c->succ_start[b + 1]) {
            int s = c->succ[next[b]++];
            if ((s >= 0) && !seen[s]) {
                seen[s] = true;
                stack[sp++] = s;
            }
        } else {
            rpo[num_post++] = b;
            sp--;
        }
    }
    for (int i = 0; i < num_post / 2; i++) {
        int t = rpo[i];
        rpo[i] = rpo[num_post - 1 - i];
        rpo[num_post - 1 - i] = t;
    }
    for (int i = 0; i < num_post; i++) {
        order[rpo[i]] = i;
    }
    c->idom[0] = 0;
    bool changed = true;
    while (changed) {
        changed = false;
        for (int r = 1; r < num_post; r++) {
            int b = rpo[r];
            int nd = -1;
            for (int k = pred_start[b]; k < pred_start[b + 1]; k++) {
                int p = pred[k];
                if ((order[p] >= 0) && (c->idom[p] >= 0)) {
                    nd = (nd < 0) ? p : intersect(c, order, p, nd);
                }
            }
            if ((nd >= 0) && (c->idom[b] != nd)) {
                c->idom[b] = nd;
                changed = true;
            }
        }
    }
    c->idom[0] = -1;
    for (int r = 0; r < num_post; r++) {
        int b = rpo[r];
        c->depth[b] = (b == 0) ? 0 : c->depth[c->idom[b]] + 1;
    }
}

static bool dominates(const il_t* c, int a, int b) {
    if ((a < 0) || (b < 0) || (c->depth[a] < 0) || (c->depth[b] < 0)) {
        return false;
    }
    while (c->depth[b] > c->depth[a]) {
        b = c->idom[b];
    }
    return a == b;
}

static bool inside(il_t* c, int h, int b);

// enclosing construct of header h (memoized), -1: none
static int parent_of(il_t* c, int h) {
    if (c->parent[h] == -2) {
        int best = -1;
        for (int o = 0; o < c->num_blocks; o++) {
            if ((o != h) && (c->merge_of[o] >= 0) && inside(c, o, h) && ((best < 0) || (c->depth[o] > c->depth[best]))) {
                best = o;
            }
        }
        c->parent[h] = best;
    }
    return c->parent[h];
}

// true when block b is in the construct of header h. The dominance rule
// alone fails for an unreachable merge (both arms of an 'if' leave a
// loop): b must also be in the construct around h.
static bool inside(il_t* c, int h, int b) {
    int mi = c->merge_of[h];
    if ((mi < 0) || (h == b) || !dominates(c, h, b) || (mi == b) || dominates(c, mi, b)) {
        return false;
    }
    int p = parent_of(c, h);
    return (p < 0) || inside(c, p, b);
}

// innermost construct around block b (not the construct of b itself when
// b is its header); breakable_only: only loops and switches. -1: none
static int innermost(il_t* c, int b, bool breakable_only) {
    int best = -1;
    for (int h = 0; h < c->num_blocks; h++) {
        if ((breakable_only && !c->breakable[h]) || !inside(c, h, b)) {
            continue;
        }
        if ((best < 0) || (c->depth[h] > c->depth[best])) {
            best = h;
        }
    }
    return best;
}

// --- inlining ---

static bool is_return(uint16_t op) {
    return (op == SPV_OP_RETURN) || (op == SPV_OP_RETURN_VALUE);
}

// copies names and decorations of callee ids to the mapped ids
static void copy_debug(il_t* c, const bool* local) {
    for (const spv_inst_t* i = c->m->sections[SPV_SEC_DEBUG].first; i; i = i->next) {
        if ((i->op == SPV_OP_NAME) && (i->ops[0] < c->map_len) && local[i->ops[0]]) {
            spv_inst_t* n = spv_new_inst(c->m, i->op, 0, 0, i->ops, i->num_ops);
            n->ops[0] = c->map[i->ops[0]];
            spv_list_append(&c->m->sections[SPV_SEC_DEBUG], n);
        }
    }
    spv_inst_t* last = c->m->sections[SPV_SEC_ANNOTATION].last;
    for (const spv_inst_t* i = c->m->sections[SPV_SEC_ANNOTATION].first; i; i = i->next) {
        if ((i->op == SPV_OP_DECORATE) && (i->ops[0] < c->map_len) && local[i->ops[0]]) {
            spv_inst_t* n = spv_new_inst(c->m, i->op, 0, 0, i->ops, i->num_ops);
            n->ops[0] = c->map[i->ops[0]];
            spv_list_append(&c->m->sections[SPV_SEC_ANNOTATION], n);
        }
        if (i == last) {
            break;
        }
    }
}

// replaces the terminator of block b
static void set_terminator(spv_module_t* m, spv_block_t* b, uint16_t op, const uint32_t* ops, int num_ops) {
    spv_inst_t* t = spv_block_terminator(b);
    if (t) {
        spv_list_remove(&b->insts, t);
    }
    append(m, b, op, 0, 0, ops, num_ops);
}

static void inline_call(il_t* c, spv_block_t* blk, spv_inst_t* call) {
    spv_module_t* m = c->m;
    const spv_func_t* callee = find_func(m, call->ops[0]);
    SKCC_ASSERT(callee);
    c->callee = callee;
    c->map_len = m->bound;
    c->map = ARENA_NEW_N(c->a, uint32_t, c->map_len);
    memset(c->map, 0, sizeof(uint32_t) * c->map_len);
    bool* local = ARENA_NEW_N(c->a, bool, c->map_len);
    memset(local, 0, c->map_len);

    // parameters are the argument pointers
    int k = 1;
    for (const spv_inst_t* p = callee->params.first; p; p = p->next, k++) {
        c->map[p->id] = call->ops[k];
    }
    // new ids for labels and results
    c->num_blocks = 0;
    for (const spv_block_t* b = callee->first; b; b = b->next) {
        c->num_blocks++;
    }
    c->blocks = ARENA_NEW_N(c->a, const spv_block_t*, c->num_blocks);
    int nb = 0;
    int num_returns = 0;
    int ret_block = -1;
    for (const spv_block_t* b = callee->first; b; b = b->next) {
        c->blocks[nb] = b;
        c->map[b->label] = spv_new_id(m);
        local[b->label] = true;
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if (i->id) {
                c->map[i->id] = spv_new_id(m);
                local[i->id] = true;
            }
            if (is_return(i->op)) {
                num_returns++;
                ret_block = nb;
            }
        }
        nb++;
    }
    copy_debug(c, local);

    // callee variables go to the first block of the caller
    SKCC_ASSERT(callee->first);
    for (const spv_inst_t* i = callee->first->insts.first; i && (i->op == SPV_OP_VARIABLE); i = i->next) {
        add_var(c, i->type, c->map[i->id]);
        if (i->num_ops > 1) {
            // initializer: a store at the call (variables live across calls)
            uint32_t ops[2] = { c->map[i->id], map_id(c, i->ops[1]) };
            spv_list_insert_before(&blk->insts, call, spv_new_inst(m, SPV_OP_STORE, 0, 0, ops, 2));
        }
    }

    bool is_void = (spv_def(m, call->type)->op == SPV_OP_TYPE_VOID);
    bool single = (c->num_blocks == 1) && (num_returns == 1);
    if (single) {
        // splice the instructions before the call
        uint32_t value = 0;
        for (const spv_inst_t* i = callee->first->insts.first; i; i = i->next) {
            if (i->op == SPV_OP_VARIABLE) {
                continue;
            }
            if (i->op == SPV_OP_RETURN_VALUE) {
                value = map_id(c, i->ops[0]);
                break;
            }
            if (i->op == SPV_OP_RETURN) {
                break;
            }
            spv_list_insert_before(&blk->insts, call, clone_inst(c, i));
        }
        spv_list_remove(&blk->insts, call);
        m->defs.items[call->id] = 0;
        if (!is_void) {
            replace_uses(c->caller, c->a, call->id, value);
        }
        return;
    }

    // split the call block: the rest goes to 'after'
    spv_block_t* after = new_block(m, spv_new_id(m));
    for (spv_inst_t* i = call->next; i;) {
        spv_inst_t* nx = i->next;
        spv_list_remove(&blk->insts, i);
        spv_list_append(&after->insts, i);
        i = nx;
    }
    spv_list_remove(&blk->insts, call);
    m->defs.items[call->id] = 0;    // form 3 defines it again (the result load)
    insert_block_after(c->caller, blk, after);
    dominators(c);
    bool top_level_return = (num_returns == 0) || ((num_returns == 1) && (innermost(c, ret_block, false) < 0));
    bool wrap = !top_level_return;

    uint32_t ret_var = 0;
    if (!is_void && wrap) {
        ret_var = new_var(c, call->type);
    }
    uint32_t flag_var = 0;
    uint32_t l_header = 0, l_cont = 0;
    spv_block_t* cur = blk;
    if (wrap) {
        l_header = spv_new_id(m);
        l_cont = spv_new_id(m);
        uint32_t br = l_header;
        append(m, blk, SPV_OP_BRANCH, 0, 0, &br, 1);
        spv_block_t* hb = new_block(m, l_header);
        uint32_t lm[3] = { after->label, l_cont, 0 };
        append(m, hb, SPV_OP_LOOP_MERGE, 0, 0, lm, 3);
        uint32_t entry = c->map[callee->first->label];
        append(m, hb, SPV_OP_BRANCH, 0, 0, &entry, 1);
        insert_block_after(c->caller, cur, hb);
        cur = hb;
    } else {
        uint32_t entry = c->map[callee->first->label];
        append(m, blk, SPV_OP_BRANCH, 0, 0, &entry, 1);
    }

    // cloned blocks
    spv_block_t** clones = ARENA_NEW_N(c->a, spv_block_t*, c->num_blocks);
    for (int bi = 0; bi < c->num_blocks; bi++) {
        const spv_block_t* b = c->blocks[bi];
        spv_block_t* nbk = new_block(m, c->map[b->label]);
        for (const spv_inst_t* i = b->insts.first; i; i = i->next) {
            if ((bi == 0) && (i->op == SPV_OP_VARIABLE)) {
                continue;
            }
            spv_list_append(&nbk->insts, clone_inst(c, i));
        }
        clones[bi] = nbk;
        insert_block_after(c->caller, cur, nbk);
        cur = nbk;
    }

    // returns
    bool* check = ARENA_NEW_N(c->a, bool, c->num_blocks);
    memset(check, 0, (size_t)c->num_blocks);
    for (int bi = 0; bi < c->num_blocks; bi++) {
        const spv_inst_t* t = spv_block_terminator(c->blocks[bi]);
        if (!t || !is_return(t->op)) {
            continue;
        }
        spv_block_t* nbk = clones[bi];
        uint32_t value = (t->op == SPV_OP_RETURN_VALUE) ? map_id(c, t->ops[0]) : 0;
        if (!wrap) {
            if (value) {
                replace_uses(c->caller, c->a, call->id, value);
            }
            set_terminator(m, nbk, SPV_OP_BRANCH, &after->label, 1);
            continue;
        }
        spv_list_remove(&nbk->insts, spv_block_terminator(nbk));
        if (value) {
            uint32_t ops[2] = { ret_var, value };
            append(m, nbk, SPV_OP_STORE, 0, 0, ops, 2);
        }
        int x = innermost(c, bi, true);
        uint32_t target = after->label;
        if (x >= 0) {
            if (!flag_var) {
                flag_var = new_var(c, spv_type_bool(m));
                uint32_t init[2] = { flag_var, spv_const_bool(m, false) };
                spv_list_insert_before(&blk->insts, spv_block_terminator(blk), spv_new_inst(m, SPV_OP_STORE, 0, 0, init, 2));
            }
            uint32_t st[2] = { flag_var, spv_const_bool(m, true) };
            append(m, nbk, SPV_OP_STORE, 0, 0, st, 2);
            target = clones[c->merge_of[x]]->label;
            check[x] = true;
        }
        append(m, nbk, SPV_OP_BRANCH, 0, 0, &target, 1);
    }
    // flag checks at the merge blocks, deepest construct first, once each
    for (;;) {
        int x = -1;
        for (int q = 0; q < c->num_blocks; q++) {
            if (check[q] && ((x < 0) || (c->depth[q] > c->depth[x]))) {
                x = q;
            }
        }
        if (x < 0) {
            break;
        }
        check[x] = false;
        int parent = innermost(c, x, true);
        uint32_t outer = after->label;
        if (parent >= 0) {
            outer = clones[c->merge_of[parent]]->label;
            check[parent] = true;
        }
        spv_block_t* mb = clones[c->merge_of[x]];
        // lowering never makes a merge block a loop header (back edges would skip the check)
        const spv_inst_t* mt = spv_block_terminator(mb);
        SKCC_ASSERT(!mt || !mt->prev || (mt->prev->op != SPV_OP_LOOP_MERGE));
        // the merge block keeps its label and becomes the check:
        // if (flag) { break outer } else { old merge block }
        spv_block_t* rest = new_block(m, spv_new_id(m));
        rest->insts = mb->insts;
        memset(&mb->insts, 0, sizeof(mb->insts));
        spv_block_t* brk_b = new_block(m, spv_new_id(m));
        uint32_t fv = spv_new_id(m);
        uint32_t ld[1] = { flag_var };
        append(m, mb, SPV_OP_LOAD, spv_type_bool(m), fv, ld, 1);
        uint32_t sm[2] = { rest->label, 0 };
        append(m, mb, SPV_OP_SELECTION_MERGE, 0, 0, sm, 2);
        uint32_t bc[3] = { fv, brk_b->label, rest->label };
        append(m, mb, SPV_OP_BRANCH_CONDITIONAL, 0, 0, bc, 3);
        append(m, brk_b, SPV_OP_BRANCH, 0, 0, &outer, 1);
        insert_block_after(c->caller, mb, brk_b);
        insert_block_after(c->caller, brk_b, rest);
        if (cur == mb) {
            cur = rest;
        }
    }
    if (wrap) {
        spv_block_t* cb = new_block(m, l_cont);
        append(m, cb, SPV_OP_BRANCH, 0, 0, &l_header, 1);
        insert_block_after(c->caller, cur, cb);
        if (!is_void) {
            spv_list_prepend(&after->insts, spv_new_inst(m, SPV_OP_LOAD, call->type, call->id, &ret_var, 1));
        }
    }
}

void inline_run(spv_module_t* m) {
    const spv_inst_t* ep = m->sections[SPV_SEC_ENTRY_POINT].first;
    if (!ep) {
        return;
    }
    il_t c;
    memset(&c, 0, sizeof(c));
    c.m = m;
    c.a = m->arena;
    c.caller = find_func(m, ep->ops[1]);
    if (!c.caller) {
        return;
    }
    // the first call each time: inlined code can have calls too
    for (bool found = true; found;) {
        found = false;
        for (spv_block_t* b = c.caller->first; b && !found; b = b->next) {
            for (spv_inst_t* i = b->insts.first; i; i = i->next) {
                if (i->op == SPV_OP_FUNCTION_CALL) {
                    inline_call(&c, b, i);
                    found = true;
                    break;
                }
            }
        }
    }
}
