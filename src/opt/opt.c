// LLM maintained
#include "opt/opt.h"
#include "opt/inline.h"
#include "opt/dce.h"
#include "opt/fold.h"

void opt_run(spv_module_t* m) {
    inline_run(m);
    for (int round = 0; round < 4; round++) {
        bool changed = fold_run(m);
        changed |= dce_run(m);
        if (!changed) {
            break;
        }
    }
}
