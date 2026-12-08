# Backends

LLM maintained.

Each text backend reads one optimized SPIR-V module (one stage) plus the
reflection data, and writes source text. Reference behaviour: sokol-shdc
`spirvcross.cc` (SPIRV-Cross options) and `wgsl.cc` (Tint). The output does
not have to match their text, but the interface (names, bind slots,
semantics) must match, because sokol_gfx.h depends on it.

## Shared rules (`back/textgen`)

- Structured control flow walker: rebuilds `if`/`else`, loops, `switch`,
  `break`, `continue`, `return` from the merge instructions.
- Expression forwarding: a pure result used once in the same block is
  written inline at its use. A load is written inline only when no store,
  call or barrier is between the load and the use. All other results get a
  local `const`/`let` temporary named `_<id>`.
- Names: `OpName` names. Names that collide with target keywords or
  built-ins get a `_` suffix. Duplicate names get `_<id>` suffix.
  Interface and resource names never change (reflection uses them),
  except where a rule below says so.
- Float literals: shortest form that reads back to the same `float`, always
  with a `.` or exponent. Integer literals: `u` suffix for uint where the
  target needs it.
- Options per vertex shader (from `@glsl_options`, `@hlsl_options`,
  `@msl_options`; WGSL has no option tag):
  - `flip_vert_y`: `pos.y = -pos.y` at the end of the entry point.
  - `fixup_clipspace`: GLSL: `pos.z = 2.0 * pos.z - pos.w`;
    HLSL and MSL: `pos.z = (pos.z + pos.w) * 0.5`.

## GLSL (glsl410, glsl430, glsl300es, glsl310es)

- `#version 410`, `#version 430`, `#version 300 es`, `#version 310 es`.
- ES: `precision mediump float; precision highp int;` and `highp` on all
  float, int and sampler declarations (same as SPIRV-Cross).
- Uniform blocks become plain uniforms. A block whose members all have
  base type float (or all int) is flattened to `uniform vec4 <name>[N]`
  (`ivec4` for int); member access becomes indexing and swizzles, matrices
  become `mat4(n[i], n[i+1], n[i+2], n[i+3])`. Other blocks become one plain
  uniform per member (`<block>.<member>` reflection names, see `06-reflection.md`).
- Textures and samplers become one combined `uniform sampler2D <tex>_<smp>`
  per used pair. `samplerShadow` pairs use `sampler2DShadow` etc.
- Vertex inputs: `layout(location=N) in`. Varyings: 410/430 use
  `layout(location=N)`. 300es/310es varyings have no location and match
  by name: fragment inputs take the name of the vertex output with the
  same location.
- Fragment outputs: `layout(location=N) out`.
- Storage buffers (430, 310es): `layout(std430, binding=N) [readonly] buffer`.
- Storage images (430, 310es compute): `layout(binding=N, <format>) [writeonly] uniform image2D`.
- `gl_VertexIndex` -> `gl_VertexID`, `gl_InstanceIndex` -> `gl_InstanceID`
  (no base vertex/instance support, as sokol-shdc).
- Entry point `main`.

## HLSL (hlsl4, hlsl5)

- Shader model 4.0 (`vs_4_0`, `ps_4_0`) or 5.0 (`vs_5_0`, `ps_5_0`, `cs_5_0`).
  hlsl4: no compute, no storage buffers, no storage images.
- Matrices: an HLSL matrix holds the transposed GLSL matrix. Declare
  `row_major` in cbuffers and buffer data. `a * b` with a matrix operand
  becomes `mul(b, a)`. Constructors and indexing then need no change.
- Uniform blocks: `cbuffer <name> : register(b<n>) { <type> <inst>_<member> : packoffset(c<k>.<comp>); }`.
- Textures: `Texture2D<float4> <name> : register(t<n>)` (`int4`, `uint4` for
  sint/uint), `TextureCube`, `Texture3D`, `Texture2DArray`, `Texture2DMS<float4>`.
- Samplers: `SamplerState` or `SamplerComparisonState`, `register(s<n>)`.
- Storage buffers: `ByteAddressBuffer` (readonly) or `RWByteAddressBuffer`,
  data access with `Load`/`Store` and `asfloat`/`asint`/`asuint` at std430 offsets.
- Storage images: `RWTexture2D<T> : register(u<n>)`.
- Stage IO: `struct <stage>_in`/`<stage>_out` with semantics.
  Vertex inputs and varyings: `TEXCOORD<location>`. `gl_Position`: `SV_Position`.
  Fragment outputs: `SV_Target<location>`. `gl_FragCoord`: `SV_Position` with
  `w = 1.0 / w`. `gl_VertexIndex`: `SV_VertexID`. `gl_InstanceIndex`:
  `SV_InstanceID`. `gl_FrontFacing`: `SV_IsFrontFace`. `gl_FragDepth`:
  `SV_Depth`. `gl_SampleMaskIn`: `SV_Coverage`. Compute ids:
  `SV_DispatchThreadID`, `SV_GroupThreadID`, `SV_GroupID`, `SV_GroupIndex`.
- `gl_PointSize`: not written (point size compat, as sokol-shdc).
- Texture functions: `Sample`, `SampleLevel`, `SampleCmp`, `SampleGrad`,
  `Load`, `GetDimensions` (through a small helper function per signature).
- Entry point `main`.

## MSL (metal_macos, metal_ios, metal_sim)

- `#include <metal_stdlib>`, `using namespace metal;`. MSL 1.2 features
  only (SPIRV-Cross default). metal_ios and metal_sim produce the same text.
- Entry point `main0`. Stage IO structs `main0_in` (`[[stage_in]]`) and
  `main0_out`: vertex inputs `[[attribute(N)]]`, varyings `[[user(locnN)]]`,
  `gl_Position` `[[position]]`, fragment outputs `[[color(N)]]`.
- Uniform blocks: `constant <T>& <name> [[buffer(n)]]`.
- Storage buffers: `const device <T>* ` (readonly) or `device <T>*`, `[[buffer(n)]]`.
- Textures: `texture2d<float>`, `texturecube<float>`, `texture3d<float>`,
  `texture2d_array<float>`, `texture2d_ms<float>`, `depth2d<float>` for depth
  sample type; `[[texture(n)]]`. Samplers: `sampler [[sampler(n)]]`.
- Storage images: `texture2d<T, access::write>` or `access::read_write`.
- Built-ins: `[[vertex_id]]`, `[[instance_id]]`, `[[front_facing]]`,
  `[[sample_mask]]`, `[[thread_position_in_grid]]`,
  `[[thread_position_in_threadgroup]]`, `[[threadgroup_position_in_grid]]`,
  `[[thread_index_in_threadgroup]]`.
- Matrices: same as GLSL (column-major, `*` unchanged).
- Compute: `threadgroup` variables for `shared`, `threadgroup_barrier(mem_flags::mem_threadgroup)`.

## WGSL

- First line: `diagnostic(off, derivative_uniformity);`.
- Uniform blocks: `@group(0) @binding(n) var<uniform> <name> : <T>;`.
- Textures: `texture_2d<f32>`, `texture_2d<i32>`, `texture_2d<u32>`,
  `texture_cube<f32>`, `texture_3d<f32>`, `texture_2d_array<f32>`,
  `texture_multisampled_2d<f32>`, `texture_depth_2d` (depth sample type).
  `@group(1) @binding(n)`.
- Samplers: `sampler` or `sampler_comparison`, `@group(1) @binding(32 + n)`.
- Storage buffers: `var<storage, read>` or `var<storage, read_write>`.
- Storage images: `texture_storage_2d<format, write>` or `read_write`.
- Entry point `main`, `@vertex`, `@fragment`, `@compute @workgroup_size(x,y,z)`.
  Parameters with `@location(N)` and `@builtin(...)`, return struct.
- All conversions explicit. `?:` becomes `select()`. `switch` needs a
  `default`. Switch fallthrough: the case body is duplicated.
- Matrices: same as GLSL.

## SPIR-V (spirv_vk)

- The optimized module, bindings changed per `06-reflection.md`. Written as
  a binary word stream.
- Entry point `main`.
