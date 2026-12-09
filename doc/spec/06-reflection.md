# Reflection and bind slots

LLM maintained.

Module `spirv/reflect`. Input: the optimized SPIR-V module of each stage of
a program. Output: `refl_stage_t` per stage module (`refl_stage()`) and
`refl_t` with the programs and the merged bindings (`refl_programs()`), used
by backends and output writers. Both functions return a result struct with
the data and `ok` (false: errors are reported). `refl_dump()` writes the text for
`--x-stop-after reflect`.

The driver reflects each stage module of each selected target family.
Programs use the stage reflection of the primary family (the family of the
first selected slang). Errors of the other families are reported only when
they are new.
Reference: `sokol-tools/src/shdc/reflection.cc`, `types/bind_slot_map.h`.

## Per stage

- Stage (vertex, fragment, compute), entry point name.
- Inputs and outputs: location, name, type, interpolation. Vertex inputs
  give the attribute base type (`SG_SHADERATTRBASETYPE_FLOAT`, `SINT`,
  `UINT`) and the HLSL semantic (`TEXCOORD`, index = location).
- Compute workgroup size.
- Resources: uniform blocks, textures, samplers, storage buffers, storage
  images, texture-sampler pairs (from `OpSampledImage`).
- Only resources that the entry point uses (its `OpEntryPoint` interface or
  a use in a reachable function) are reflected, as in sokol-shdc.
- A resource without `layout(binding=N)` is an error at the declaration
  line (column 0), with the glslang text:
  `'binding' : uniform/buffer blocks require layout(binding=X)` or
  `'binding' : sampler/texture/image requires layout(binding=X)`.
- Errors about one resource or one stage input or output (also an
  interface block) are at the declaration line (column 0); other
  reflection errors are at the snippet or program tag.

## Resource data

| Kind | Data |
|------|------|
| uniform block | slot (= GLSL binding), name, instance name (`_<id>` when anonymous), std140 layout (size not rounded; the C struct and `desc.size` round up to 16), members (name, type, array count, offset), flattened flag |
| texture | slot, name, image type (2D, CUBE, 3D, ARRAY), sample type, multisampled |
| sampler | slot, name, sampler type |
| storage buffer | slot, name, readonly, struct type info (for the C struct), std430 size of one item |
| storage image | slot, name, image type, access format, writeonly |
| texture-sampler pair | texture slot, sampler slot, GLSL name `<tex>_<smp>` |

Storage image access: `writeonly` is true for a `writeonly` image and for an
image that the shader never reads (no `imageLoad`, no image atomic), as the
sokol-shdc reflection (SPIRV-Cross deduces the access). sokol_gfx uses the
flag for the GL image binding and the WebGPU bind group layout
(`write-only`, else `read-write`). An image without reads and writes (only
`imageSize()`) is `writeonly`. sokol_gfx has no readonly storage images
(use a texture instead), so a declared `readonly` storage image is an error
(see "sokol-shdc rules"), and so is an image that the shader never writes
("storage images cannot be readonly, the shader never writes it (use
regular textures instead)"). sokol-shdc accepts the second case; it then
fails in sokol_gfx or in the backend compiler.

## Type inference

- Texture sample type: from the texture type (`texture2D` = float,
  `itexture2D` = sint, `utexture2D` = uint), and `depth` when the texture is
  used with a `samplerShadow`. An `@image_sample_type` tag overrides the result.
- Sampler type: `comparison` for `samplerShadow`, else `filtering`. A
  `@sampler_type` tag overrides the result. There is no `nonfiltering`
  inference and no pair compatibility check (sokol-shdc has neither;
  sokol_gfx.h validates the pairs at run time).

## sokol-shdc rules

The resource rules in `03-glsl-language.md` (section "sokol-shdc rules")
are checked here, on the reflection data, with the sokol-shdc error texts.

## Program merge

- Programs are sorted by name (sokol-shdc keeps them in a `std::map`). The
  output and the merge errors follow this order.
- Resources stay in declaration order. sokol-shdc uses the SPIR-V id order
  of glslang, which follows the first use; the order only changes the
  order of `#define` lines and reflection-function branches, not slots.
- Vertex outputs and fragment inputs match by location and name (as
  sokol-shdc, the type is not compared). A mismatch is an error. The name
  of an interface block (`out Blk { ... } vo;`) is the block name `Blk`,
  not the instance name (SPIRV-Cross resource name), at the location of
  the block.
- Bind slots are per program, not per stage: two resources of one kind in
  the same program can't use the same binding, also in different stages.
  A resource with the same name in two stages is a conflict.
- Across programs, resources with the same name must have the same
  definition ("conflicting ... definitions found for ..."). "The same"
  compares exactly what sokol-shdc compares (the `equals()` functions in
  `types/reflection/`), and the first definition wins:
  - uniform block: stage, name, flattened, layout (not the slot, not the
    instance name);
  - storage buffer: stage, slot, name, readonly, layout;
  - storage image: stage, slot, name, image type, access format;
  - texture: stage, slot, name, image type, sample type, multisampled;
  - sampler: stage, slot, name, sampler type;
  - texture-sampler pair: stage, name, texture name, sampler name;
  - layout (`Type::equals`): struct type name, base type, columns, rows,
    array flag, offset, size, alignment, matrix and array stride, array
    count, number of members, each member recursively.
  Not compared, probably an oversight in sokol-shdc that skcc copies to
  stay compatible: struct member names (a block `{ vec4 a; }` in one
  program and `{ vec4 b; }` in another merge, and the C struct of the
  uniform block gets the first names, so the other program's code and the
  struct disagree), and the `writeonly` flag of a storage image. The merged
  bindings (header comment, C structs, bind slot constants) keep the
  values of the first program; each program's `sg_shader_desc` uses its
  own bindings, so its `writeonly` flag is right. When sokol-shdc starts to
  compare them, skcc should follow.

## Backend bind slots

Assigned per stage by `slots_allocate()` (module `spirv/slots`), same as
sokol-shdc `allocate_backend_slots()`. This module is the only place that
knows the sokol_gfx.h binding model: the groups, sets and base numbers are
one table (`model`) in `slots.c`. Backends and output writers read the
slot fields of the reflection data (the nested struct `bind` of each
resource: `hlsl_*`, `msl_*`, `wgsl_group`, `wgsl_binding`, `spirv_set`,
`spirv_binding`, `glsl_binding`) and never compute bind numbers
themselves.

| Target | Uniform block i | Texture view i | Storage buffer view i | Storage image view i | Sampler i |
|--------|-----------------|----------------|-----------------------|----------------------|-----------|
| GLSL | flattened, by name | by pair name | `binding = i` | `binding = k++` (compute only) | by pair name |
| HLSL | `b(i)` | `t(k++)` | readonly: `t(k++)`, else `u(u++)` | `u(u++)` | `s(i)` |
| MSL | `buffer(i)` | `texture(m++)` | `buffer(8 + n++)` | `texture(m++)` | `sampler(i)` |
| WGSL | `@group(0) @binding(i)` | `@group(1) @binding(i)` | `@group(1) @binding(i)` | `@group(1) @binding(i)` | `@group(1) @binding(32 + i)` |
| SPIR-V | `set=0 binding=i` | `set=1 binding=i` | `set=1 binding=i` | `set=1 binding=i` | `set=1 binding=32 + i` |

- The counters `k`, `u`, `m`, `n` start at 0 for each stage and count in
  view slot order. Exception: in fragment shaders `u` starts at
  `max fragment output location + 1` (UAV slots must not overlap render targets).
- Limits (sokol_gfx.h): 8 uniform blocks, 32 views, 14 samplers
  (`SG_MAX_SAMPLER_BINDSLOTS`), 32 texture-sampler pairs, 16 vertex
  attributes, 8 color outputs, 16 uniform block members (GLSL, not flattened).
  The member limit is checked in `job` only when a GLSL language is
  compiled: error `uniform block '<name>': too many members for GLSL (<n>,
  maximum is 16)` at the block declaration. sokol-shdc does not check it
  (its C header then writes past `glsl_uniforms[]`).
- Stage input and output locations: vertex inputs 0..15
  (`SG_MAX_VERTEX_ATTRIBUTES`), fragment outputs 0..7
  (`SG_MAX_COLOR_ATTACHMENTS`), other stage inputs and outputs (the
  vertex-fragment interface) 0..15 (the 16 attribute slots of the
  reflection, as sokol-shdc). A larger location is an error at the snippet,
  for example `vertex input 'extra': location 20 is too large (max 15)`,
  `stage output 'v': location 17 is too large (max 15)`, `fragment output
  'c': location 8 is too large (max 7)`. Only the first location of a
  variable is checked. sokol-shdc crashes on such input.
