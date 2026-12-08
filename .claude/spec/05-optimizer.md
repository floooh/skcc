# Optimizer

LLM maintained.

Three passes on the IR. Order: inline, then fold and dce until no change
(at most 4 rounds). The passes keep the backend contract (`04-spirv-ir.md`).

## opt/inline

- Inline every function call into the entry point (exhaustive, as
  spirv-opt `InlineExhaustive`). After this pass the module has one function.
- Parameters: `in` parameters become `Function` variables with an initial
  store. `out`/`inout` pointer parameters are replaced by the pointer of
  the caller.
- Early `return` inside the callee: the inlined body is wrapped in a
  single-iteration loop construct (`do { ... } while(false)`), and `return`
  becomes a store to the return value variable plus `break` (spirv-opt
  `MergeReturn` method). This keeps structured control flow.
- Recursion is rejected by `front/sema`, so inlining always ends.

## opt/fold

- Constant folding of arithmetic, logic, compare, conversion, composite
  construct and extract, swizzle (`OpVectorShuffle`) and GLSL.std.450
  functions with constant arguments, where the result is exact. No folding
  of transcendental functions (results can differ from GPU results).
- Integer folding uses wrap-around arithmetic. Division by zero is not
  folded.
- Float folding uses `float` (32-bit) arithmetic.
- Branch folding: `OpBranchConditional` and `OpSwitch` with a constant
  selector become `OpBranch`. The dead blocks are removed by dce.
- Simple identities: `x * 1`, `x + 0`, `x * 0` for integers only (float
  `x * 0` is not 0 for NaN/Inf).

## opt/dce

- Remove instructions without side effects whose result is not used.
- Remove blocks that are not reachable from the entry block, and fix the
  merge instructions of constructs that lose a branch.
- Remove functions that are not called (after inlining: all but the entry point).
- Remove unused types, constants, global variables, names and decorations.
- Keep all interface variables of the entry point, also unused ones
  (reflection needs them, as spirv-opt `AggressiveDCE(preserveInterface)`).
- Remove stores to `Function` variables that are never loaded, and the variables.

## Not done

No mem2reg, no load/store forwarding across blocks, no common
subexpression elimination, no loop unrolling. Backends do expression
forwarding (see `07-backends.md`), so the output is still readable.
