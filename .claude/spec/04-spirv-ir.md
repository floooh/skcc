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

- SPIR-V 1.0. Capabilities: `Shader`, plus `ImageQuery`,
  `StorageImageWriteWithoutFormat`, `SampleRateShading` when used.
- `OpExtInstImport "GLSL.std.450"`, `OpMemoryModel Logical GLSL450`.
- One entry point per module (one module per shader stage).
- Debug: `OpSource GLSL 450`, `OpName` for user variables, functions, struct
  types, and `OpMemberName` for struct members. Backends use these names.
- Decorations: `Location`, `Binding`, `DescriptorSet`, `BuiltIn`, `Block`,
  `Offset`, `ArrayStride`, `MatrixStride`, `ColMajor`, `Flat`,
  `NoPerspective`, `Centroid`, `NonWritable`, `NonReadable`.
  Descriptor set: 0 for uniform blocks, 1 for all other resources.
  The front end writes the GLSL bindings. `spirv/reflect` computes the
  backend bind slots (see `06-reflection.md`). The `spirv_vk` writer patches
  the bindings to the sokol_gfx Vulkan rules.
- Vertex inputs, fragment outputs and stage interface variables are
  `Input`/`Output` globals. Built-ins are separate variables (no
  `gl_PerVertex` block). `gl_Position` and `gl_PointSize` are `Output`
  variables decorated `BuiltIn`.

## Restrictions on skcc SPIR-V (backend contract)

The front end and optimizer keep these rules. Backends assert them.

1. Structured control flow only: every conditional branch and switch has an
   `OpSelectionMerge`, every loop header has an `OpLoopMerge`. Each block
   is in exactly one construct. No irreducible control flow.
2. No `OpPhi`. Values that cross blocks go through `Function` variables.
   Exception: none. (Short-circuit `&&`, `||`, `?:` use a temporary variable.)
3. All `OpVariable` with `Function` storage are in the first block.
4. No pointers as function parameters after inlining. Before inlining,
   `out`/`inout` parameters are `Function` pointers.
5. Access chains have only `Function`, `Private`, `Input`, `Output`,
   `Uniform`, `StorageBuffer`, `Workgroup` base storage.
6. Images and samplers are loaded with `OpLoad` right before use and
   combined with `OpSampledImage` in the same block.
7. Ids are dense. The id bound is the highest id + 1.

## In-memory IR (`spirv/spv`)

- `spv_module_t`: header values, and instruction lists per logical section
  (capabilities, ext imports, memory model, entry point, execution modes,
  debug names, decorations, types/constants/globals, functions).
- `spv_inst_t`: opcode, result type id, result id, operand words
  (`uint32_t*` + count). Instructions are arena allocated. Lists are
  doubly linked, so passes can insert and remove.
- `spv_func_t`: function instruction, parameters, list of `spv_block_t`.
- `spv_block_t`: label id, instruction list, terminator.
- An id table maps each id to its defining instruction.
- Types and constants are unique: the builder returns the existing id for
  an equal type or constant (lookup by linear search or a small hash).
- `spv_write()` makes the binary word stream. `spv_read()` parses a binary
  stream (for tests and for `--spirv-in` debugging), only for the skcc subset.
- `spv_dump()` writes a text listing similar to `spirv-dis` for tests and
  debugging.
