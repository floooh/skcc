# Reflection and bind slots

LLM maintained.

Module `spirv/reflect`. Input: the optimized SPIR-V module of each stage of
a program. Output: `refl_program_t`, used by backends and output writers.
Reference: `sokol-tools/src/shdc/reflection.cc`, `types/bind_slot_map.h`.

## Per stage

- Stage (vertex, fragment, compute), entry point name.
- Inputs and outputs: location, name, type, interpolation. Vertex inputs
  give the attribute base type (`SG_SHADERATTRBASETYPE_FLOAT`, `SINT`,
  `UINT`) and the HLSL semantic (`TEXCOORD`, index = location).
- Compute workgroup size.
- Resources: uniform blocks, textures, samplers, storage buffers, storage
  images, texture-sampler pairs (from `OpSampledImage`).

## Resource data

| Kind | Data |
|------|------|
| uniform block | slot (= GLSL binding), name, instance name, size (std140, rounded up to 16), members (name, type, array count, offset), flattened flag |
| texture | slot, name, image type (2D, CUBE, 3D, ARRAY), sample type, multisampled |
| sampler | slot, name, sampler type |
| storage buffer | slot, name, readonly, struct type info (for the C struct), std430 size of one item |
| storage image | slot, name, image type, access format, writeonly |
| texture-sampler pair | texture slot, sampler slot, GLSL name `<tex>_<smp>` |

## Type inference

- Texture sample type: from the texture type (`texture2D` = float,
  `itexture2D` = sint, `utexture2D` = uint), and `depth` when the texture is
  used with a `samplerShadow`. An `@image_sample_type` tag overrides the result.
- Sampler type: `comparison` for `samplerShadow`, else `filtering`. If a
  texture with sample type sint, uint or unfilterable_float is used with
  the sampler: `nonfiltering`. A `@sampler_type` tag overrides the result.
- A texture-sampler pair with incompatible types is an error (same checks as
  sokol-shdc).

## sokol-shdc rules

The resource rules in `03-glsl-language.md` (section "sokol-shdc rules")
are checked here, on the reflection data, with the sokol-shdc error texts.

## Program merge

- Vertex outputs and fragment inputs match by location. A type mismatch is an error.
- A resource used in two stages: same slot, same declaration, merged into
  one entry with both stages.
- Resource name conflicts (same name, different slot): error.

## Backend bind slots

Assigned per stage, same as sokol-shdc `allocate_backend_slots()`:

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
