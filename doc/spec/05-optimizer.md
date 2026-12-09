# Optimizer

LLM maintained.

Three passes on the IR, run by `opt/opt` (`opt_run()`): inline, then fold
and dce until nothing changes (at most 4 rounds). The passes keep the
backend contract (`04-spirv-ir.md`). The driver runs the optimizer after
lowering, except with `--x-no-opt` or `--x-stop-after lower`.

## opt/inline

- Inline every function call into the entry point (exhaustive, as
  spirv-opt `InlineExhaustive`), also the calls in inlined code. After
  inlining and dce the module has one function.
- Parameters: lowering passes pointers (the caller copies `in` values to a
  `Function` variable and copies `out`/`inout` values back), so the
  callee parameters are replaced by the argument pointers. Opaque
  parameters become the global texture and sampler variables.
- Callee variables move to the first block of the caller, with new ids and
  copied names. An initializer becomes a store at the call.
- Three forms, by the shape of the callee:
  1. One block with one return: the instructions are copied before the
     call; uses of the call result use the return value.
  2. Several blocks, at most one return and outside of all constructs: the
     call block is split, the callee blocks are inserted between the two
     parts, the return branches to the second part.
  3. Other callees: the body is wrapped in a single-iteration loop
     (`OpLoopMerge` with an unreachable continue block). A return stores
     the value to a variable and branches to the loop merge (`break`).
     A return inside a loop or switch of the callee sets a `bool` flag
     variable and branches to the merge of the innermost loop or switch.
     Each such merge block gets a check `if (flag) break` to the next
     outer loop or switch, up to the wrapper (spirv-opt `MergeReturn`
     method). Constructs come from the dominator tree of the callee.
- Recursion is rejected by `front/sema`, so inlining always ends.

## opt/fold

One pass over the blocks in order (definitions come before uses). A map
gives the replacement of each folded result; operands are rewritten
before their instruction is folded. Folded instructions stay until dce.

- Constant folding of 32-bit scalars and vectors: arithmetic, logic,
  compares, bit operations, shifts (amount < 32), conversions, bitcast,
  `OpCompositeConstruct` (also arrays, matrices, structs of constants),
  `OpCompositeExtract` (of constants and of `OpCompositeConstruct`),
  `OpVectorShuffle`, `OpVectorTimesScalar`, `OpSelect`, `OpCopyObject`.
- GLSL.std.450 with exact results: `FAbs`, `SAbs`, `FSign`, `SSign`,
  `Floor`, `Ceil`, `Trunc`, `FMin`/`FMax`/`FClamp` (not for NaN),
  `SMin`/`SMax`/`SClamp`, `UMin`/`UMax`/`UClamp`, `Step`. No folding of
  transcendental functions (results can differ from GPU results).
- Integer folding uses wrap-around arithmetic. Integer division by zero,
  `INT_MIN / -1`, float division by zero and out-of-range float to int
  conversions (also NaN) are not folded: the GPU decides at run time. The
  front end must give such constant expressions a value and saturates
  (`03-glsl-language.md`, constant folding). Float folding uses `float`
  (32-bit) arithmetic.
- Identities with one constant operand, only for integers and bools:
  `x + 0`, `x - 0`, `x * 1`, `x * 0`, `true && x`, `false && x`,
  `false || x`, `true || x` (float `x * 0` is not 0 for NaN/Inf). Only
  when the operand types equal the result type.
- Store-to-load forwarding in one block, for whole `Function` variables:
  a load after a store to the same variable uses the stored value. A
  store to a part of the variable (access chain) or a function call stops
  the forwarding. Variables that are then only written are removed by dce.
- Branch folding: `OpBranchConditional` with a constant condition becomes
  `OpBranch`, its `OpSelectionMerge` is removed. Not for loop headers and
  back edges (do-while conditions). `OpSwitch` with a constant selector
  keeps its merge and gets only the taken target as default, so `break`
  in the cases stays valid. Dead blocks are removed by dce.

## opt/dce

- Remove functions that are not called (after inlining: all but the entry point).
- Remove blocks that are not reachable from the entry block. Merge and
  continue targets of reachable headers stay: an unreachable merge block
  gets only `OpUnreachable`, an unreachable continue target only
  `OpBranch` to its loop header (contract rule 8).
- Remove `Function` variables that are only written (stores and access
  chains), with their stores.
- Remove instructions without side effects whose result is not used
  (use counts, repeated until nothing changes). Side effects: function
  calls, atomics, variables, instructions without a result.
- Remove unused types, constants and global variables: ids reachable from
  the entry point (with its interface), the execution modes, the function
  bodies, and constants decorated `BuiltIn` stay. All interface variables
  of the entry point stay, also unused ones (reflection needs them, as
  spirv-opt `AggressiveDCE(preserveInterface)`).
- Remove names and decorations of ids that are gone.

## Cost

The passes are linear in the size of the module (the inlined code
included), so large shaders (thousands of calls, long call chains) do not
take quadratic time or memory:

- inline: one scan over the caller. After a call is inlined, the scan
  continues at the inlined code (the code before it has no calls). The
  id map, the functions by id, and the names and decorations of each
  callee are tables made once (the callees do not change); the map
  entries of a callee are reset after each call. New variables go after
  the last variable (a cursor). Uses of call results are recorded and
  replaced in one pass at the end (a value can be the result of a later
  inlined call: the replacement follows the chain). The split of a call
  block moves the list tail at once.
- fold: a table of the loop headers, made once per run. New constants
  come from the unique map of the module (`spirv/spv`), not from a search
  over all globals.
- dce: a label to block table per function for the reachability walk.
  The live functions come from a worklist from the entry point and a
  function id to function table, made once per run (no search per call,
  no C recursion per call level).

The callee analysis (dominators, constructs) is done per call; its cost
depends on the size of the callee only.

## Not done

No mem2reg, no load/store forwarding across blocks, no common
subexpression elimination, no loop unrolling, no block merging. Backends do
expression forwarding (see `07-backends.md`), so the output is still readable.
