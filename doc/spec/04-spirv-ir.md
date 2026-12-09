# SPIR-V intermediate format

LLM maintained.

## Why SPIR-V

- A known, documented format with a validator (`spirv-val`) for tests.
- The `spirv_vk` target is the binary itself.
- Structured control flow (merge instructions) keeps the backends simple.

skcc writes its own opcode and enum tables (`spirv/spv.h`), with only the
values it uses. Source: the SPIR-V 1.0 specification and `GLSL.std.450`.
skcc does not include the Khronos headers (no external dependency).

## Module shape

- SPIR-V 1.0, validated for `vulkan1.0`. Capabilities: `Shader`, plus the
  capabilities of the used features (`Float64`, `ClipDistance`,
  `ImageQuery`, `SampleRateShading`, `StorageImageWriteWithoutFormat`, ...).
- `OpExtInstImport "GLSL.std.450"`, `OpMemoryModel Logical GLSL450`.
- One entry point per module (one module per shader stage). The entry point
  lists all `Input` and `Output` variables that the stage uses.
- Execution modes: fragment `OriginUpperLeft`, `DepthReplacing` when the
  shader writes `gl_FragDepth`, `DepthGreater`/`DepthLess`/`DepthUnchanged`
  and `EarlyFragmentTests` from layout qualifiers; compute `LocalSize`.
- Debug: `OpSource GLSL 450`, `OpName` for user variables, functions, struct
  types, and `OpMemberName` for struct members. Backends use these names.
  Struct type names, struct member names and `Input`/`Output` variable names that are in the
  SPIRV-Cross GLSL reserved list (`CompilerGLSL::replace_illegal_names`,
  for example `min`, `texture`, `filter`) get a `_` prefix, because
  sokol-shdc reflects these renamed names into C structs, `ATTR_` defines
  and GL uniform names.
- Decorations: `Location`, `Component`, `Index`, `Binding`, `DescriptorSet`,
  `BuiltIn`, `Block`, `BufferBlock`, `Offset`, `ArrayStride`,
  `MatrixStride`, `ColMajor`, `RowMajor`, `Flat`, `NoPerspective`,
  `Centroid`, `Sample`, `Invariant`, `SpecId`, `NonWritable`,
  `NonReadable`, `Coherent`, `Volatile`, `Restrict`.
- Descriptor set when the shader has no `set`: 0 for uniform blocks, 1 for
  all other resources. Binding when the shader has no `binding`: 0.
  `spirv/reflect` computes the backend bind slots (see `06-reflection.md`).
  The `spirv_vk` writer patches the bindings to the sokol_gfx Vulkan rules.
- Uniform blocks: `Uniform` storage, `Block`. Buffer blocks: `Uniform`
  storage, `BufferBlock` (SPIR-V 1.0 has no `StorageBuffer`). Push
  constant blocks: `PushConstant` storage. Textures, samplers and images:
  `UniformConstant` storage.
- Vertex inputs, fragment outputs and stage interface variables are
  `Input`/`Output` globals. Built-ins are separate variables (no
  `gl_PerVertex` block). `gl_Position` and `gl_PointSize` are `Output`
  variables decorated `BuiltIn`. `gl_WorkGroupSize` is a constant (an
  `OpSpecConstantComposite` decorated `BuiltIn WorkgroupSize` when a size
  has a `local_size_*_id`).

## Restrictions on skcc SPIR-V (backend contract)

The front end and optimizer keep these rules. Backends assert them.

1. Structured control flow only: every conditional branch and switch has an
   `OpSelectionMerge`, every loop header has an `OpLoopMerge`. Each block
   is in exactly one construct. No irreducible control flow.
2. No `OpPhi`. Values that cross blocks go through `Function` variables.
   Short-circuit `&&`, `||` and `?:` use a temporary variable and a
   selection. Exceptions (the rules of glslang, so the result is safe and
   matches sokol-shdc): the right operand of `&&` and `||` is evaluated in
   the same block (`OpLogicalAnd`, `OpLogicalOr`) when it is trivial
   (glslang `isTrivial()`): a leaf, or one compare, `!`, `^^`, conversion
   to `bool`, constant index, struct member, single component, `any()` or
   `all()` with leaf operands. A leaf is a constant or a local variable, an
   `in`/`inout` parameter, a global, a constant or a uniform (block)
   variable; not a pipeline input, built-in, buffer or shared variable,
   and not a member of a block without instance name (a member access).
   So a right operand never reads a buffer, divides or calls a function.
   Both operands of a scalar or vector `?:` are evaluated in the same block
   (`OpSelect`) when each is a variable (not a member) or a constant.
3. All `OpVariable` with `Function` storage are in the first block.
4. After inlining there is one function and no `OpFunctionCall`. Before inlining,
   all non-opaque parameters are `Function` pointers (the caller copies
   the arguments in and `out`/`inout` values back), and opaque parameters
   are `UniformConstant` pointers.
5. Access chains have only `Function`, `Private`, `Input`, `Output`,
   `Uniform`, `PushConstant`, `UniformConstant`, `Workgroup` base storage.
6. Images and samplers are loaded with `OpLoad` right before use and
   combined with `OpSampledImage` in the same block.
7. The id bound is larger than every id. Lowering makes dense ids; the
   optimizer leaves gaps (removed ids are not reused).
8. Every block ends with one terminator. Code after `return`, `break`,
   `continue` or `discard` is not emitted. A merge block that no path
   reaches has only `OpUnreachable`; a continue target that no path reaches
   has only `OpBranch` to the loop header.
9. Each instruction has at most 65535 words (the 16-bit word count of the
   binary). Lowering checks all instructions at the end
   (`lower_check_sizes()`) and reports a too long one as an error (for
   example "an array or struct value has too many elements (SPIR-V limit:
   65532)" for a 65533-element constant array); `spv_write()` asserts it.

## In-memory IR (`spirv/spv`)

- `spv_module_t`: header values, and instruction lists per logical section
  (capabilities, ext imports, memory model, entry point, execution modes,
  debug names, decorations, types/constants/globals, functions).
- `spv_inst_t`: opcode, result type id, result id, operand words
  (`uint32_t*` + count). Instructions are arena allocated. Lists are
  doubly linked, so passes can insert and remove.
- `spv_func_t`: function instruction, parameters, list of `spv_block_t`,
  source location of the definition (`loc`, set by `spirv/lower`, line 0
  for a module from `spv_read()`; for backend messages).
- `spv_block_t`: label id, instruction list, terminator.
- An id table maps each id to its defining instruction.
- Types and constants are unique: the builder returns the existing id for
  an equal type or constant (`spv_type()`, `spv_constant()`,
  `spv_find_global()`). The result is the first global instruction in
  section order with the same opcode, result type and operands that is not
  `SPV_INST_DISTINCT` (also when there are duplicates, e.g. after
  `spv_read()` or from spec constants). A `base/map` in the module
  (`unique`) maps (opcode, type, operands) to the id of that instruction.
  It takes the new global instructions on each lookup (all after the last
  one it has). Global instructions are only appended (new ones) or removed
  (`opt/dce`); a removed instruction is not linked. A lookup checks that
  the instruction of the id is still in the section and has the same
  values, else it makes the map again from the section (also when its
  last instruction is gone), then falls back to the linear search. So a
  pass can remove globals without updating the map. A pass must not
  insert a global instruction before others or change the opcode, type,
  operands or flags of a global in place (the map would miss it;
  `spv_type_distinct()` sets the flag before the next lookup). Do not
  copy a module struct (the map is shared).
- `spv_write()` makes the binary word stream. `spv_read()` parses a binary
  stream, only for the skcc subset: the command line tool reads the
  `spirv_vk` binary back for the SPIR-V text listing in its output
  (`src/out/out.c`), and the tests use it.
- `spv_dump()` writes a text listing similar to `spirv-dis` for tests and
  debugging.
- String operands (`OpName`, `OpMemberName`, `OpEntryPoint`,
  `OpExtInstImport`): `spv_put_str()` packs the characters little-endian
  into words, as the SPIR-V spec requires. Read them only with
  `spv_get_str()` (byte by byte from the words, ends at the first 0 byte or
  at the last operand), never as `(const char*)&ops[k]`: on a big-endian
  host the bytes of a word are in the other order. On a little-endian host
  `spv_get_str()` gives a view into the words, else a copy in the arena.

## Lowering (`spirv/lower`)

`lower_run()` turns the checked AST of one stage (`front/sema`) into a
`spv_module_t`. Rules:

- Only `main` and the functions it reaches are lowered, in pre-order
  (`main` first, depth first, calls in order, each function once;
  `lower_collect_funcs()`, an explicit stack, see `03-glsl-language.md`).
  This is the order of the functions in the module.
  Global initializers run at the start of `main`, in declaration order.
  A non-void function that ends without `return` returns `OpConstantNull`.
- Types are cached per (type, layout rule, row-major, image format).
  Structs and arrays inside blocks are separate types with `Offset`,
  `ArrayStride`, `MatrixStride` and `ColMajor`/`RowMajor` (std140, std430).
  The same struct used as a plain value is a third type without layout.
- `bool` in a block is stored as `uint`. Loads convert with
  `OpINotEqual`, stores with `OpSelect`. Arrays and structs with a
  different layout are rebuilt member by member.
- Locations: explicit locations (variables and block members) are
  reserved first. Variables without a location get the next free
  locations, in declaration order (as glslang auto-mapping). An io block
  whose members have locations gets no `Location` itself.
- Separate textures (`texture2D`, ...) have `depth` 0 in `OpTypeImage`.
  The shadow-ness comes from the `samplerShadow` constructor: the
  `OpSampledImage` type is the type of the constructed sampler.
- Implicit-LOD lookups outside fragment shaders become `ExplicitLod`
  with `Lod 0`.
- Texture offsets use `ConstOffset` when the value is a constant or a
  specialization constant instruction, else `Offset`.
- A vector constructor of specialization constants is an
  `OpSpecConstantComposite`.
