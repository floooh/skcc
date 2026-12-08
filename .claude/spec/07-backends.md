# Backends

LLM maintained.

Each text backend reads one optimized SPIR-V module (one stage) plus the
reflection data, and writes source text. Reference behaviour: sokol-shdc
`spirvcross.cc` (SPIRV-Cross options) and `wgsl.cc` (Tint). The output does
not have to match their text, but the interface (names, bind slots,
semantics) must match, because sokol_gfx.h depends on it.

## Shared rules (`back/textgen`)

`back/textgen` holds the parts that all text backends share: lookups in
the module, names, expression strings, and the function body walker. A
backend gives hooks (`expr`, `constant`, `stmt`, `decl`, `kind`,
`before_return`) and writes the declarations itself.

- Structured control flow walker: rebuilds the statements from the merge
  instructions.
  - Loops become `for (;;) { ... }`. The continue block is copied before
    each `continue;` and at the end of the body. A loop exit is
    `if (c) { break; }`.
  - `if`/`else` come from `OpSelectionMerge`. A conditional exit without a
    merge becomes `if (c) { break; }` or `if (c) { continue; }`.
  - `switch`: cases in block order, each case body in braces, fallthrough
    as in the source; the last case gets `break;`. Cases that branch
    straight to the merge block get an own `case N: { break; }` group
    when `default` is not the merge block.
  - A void `return` at the end of a function is not written. The
    `before_return` hook runs before each return of the entry point (for
    the vertex shader options).
  - Unsupported forms are errors: `OpPhi`, a jump out of a nested loop or
    switch, a loop exit in a continue block inside a switch.
- Expression forwarding: each result has a kind (pure, load, side effect,
  inline, custom).
  - A pure result or a load used once in the same block is written at its
    use. A load is not moved over a memory write (store, image store,
    barrier, call or other side effect).
  - Pointers (access chains) and opaque values are always written inline.
  - All other results get a temporary named `_<id>`. A temporary used in
    another block is declared at the top of the function.
- Names: `OpName` names. Runs of `__` become `_` (reserved in GLSL).
  Names that collide with target keywords, or start with `gl_`, get a `_`
  suffix. Duplicate names get a `_<id>` suffix. Interface and resource
  names never change (reflection uses them), except where a rule below
  says so.
- Float literals: shortest form that reads back to the same `float`, always
  with a `.` or exponent. Integer literals: `u` suffix for uint where the
  target needs it.
- Options per vertex shader (from `@glsl_options`, `@hlsl_options`,
  `@msl_options`; WGSL has no option tag):
  - `flip_vert_y`: `pos.y = -pos.y` at the end of the entry point.
  - `fixup_clipspace`: GLSL: `pos.z = 2.0 * pos.z - pos.w`;
    HLSL and MSL: `pos.z = (pos.z + pos.w) * 0.5`.

## GLSL (glsl410, glsl430, glsl300es, glsl310es)

Module `back/glsl`, entry `glsl_gen()` (one stage module, one slang).

- `#version 410`, `#version 430`, `#version 300 es`, `#version 310 es`.
- ES: `#extension` lines first (for example `GL_OES_sample_variables` when
  `gl_SampleID`, `gl_SamplePosition` or `gl_SampleMask` is used), then for
  fragment shaders `precision mediump float; precision highp int;`, for
  compute shaders `precision highp float; precision highp int;`. `highp`
  on all opaque declarations, and on numeric declarations in fragment
  shaders (same as SPIRV-Cross).
- Features that the version does not have (storage buffers and images
  before 430/310es, `textureGather` before 400/310es, arrays of arrays
  before 430/310es, double, 64-bit integers, ...) are an error
  "`<feature>` is not supported by `<slang>`", once per feature.
- Uniform blocks become plain uniforms. A block whose members all have
  base type float (or all signed int) is flattened to `uniform vec4 <name>[N]`
  (`ivec4` for int). A member access becomes a byte offset: constant
  offsets give `n[i].xy` swizzles, dynamic indices count in vec4 units.
  Matrices become `matN(n[i], n[i+1], ...)`. Row-major matrices are an
  error. Other blocks become `struct <block> { ... }; uniform <block> <inst>;`
  (`<inst>.<member>` reflection names, see `08-output-formats.md`).
- Textures and samplers become one combined `uniform sampler2D <tex>_<smp>`
  per used pair. Shadow pairs use `sampler2DShadow` etc. Depth-compare
  coordinates use only the components the image type needs.
- Functions with texture or sampler parameters are an error until the
  inliner exists (milestone 5).
- Vertex inputs: `layout(location = N) in`. Varyings: 410/430/310es use
  `layout(location = N)`. 300es varyings have no location and match by
  name; the program linking check makes the vertex output and fragment
  input names equal, so no renaming is needed.
- Fragment outputs: `layout(location = N) out`.
- Storage buffers (430, 310es): `layout(binding = N, std430) [readonly] buffer`.
- Storage images (430, 310es compute): `layout(binding = N, <format>) [writeonly] uniform image2D`.
  310es allows only the ES formats (`rgba32f`, `rgba16f`, `r32f`,
  `rgba8`, `rgba8_snorm`, `rgba32i/ui`, `rgba16i/ui`, `rgba8i/ui`, `r32i/ui`).
- Function parameters are `inout` (SPIR-V passes pointers).
- `gl_VertexIndex` -> `gl_VertexID`, `gl_InstanceIndex` -> `gl_InstanceID`
  (no base vertex/instance support, as sokol-shdc).
- Entry point `main`.

## HLSL (hlsl4, hlsl5)

Module `back/hlsl`, entry `hlsl_gen()`. The HLSL, MSL and WGSL backends need
the optimizer output: one function (the entry point), no calls.

- Shader model 4.0 (`vs_4_0`, `ps_4_0`) or 5.0 (`vs_5_0`, `ps_5_0`, `cs_5_0`).
  hlsl4: no compute, no storage buffers, no storage images, no
  `textureGather`, no fine/coarse derivatives, no `gl_SampleID`.
- Not supported (error): `double`, 64-bit integers, `inverse`, `asinh`,
  `acosh`, `atanh`, `interpolateAt*`, `bitfieldInsert`/`bitfieldExtract`,
  `gl_PointCoord`, `gl_SamplePosition`, `gl_HelperInvocation`,
  `gl_NumWorkGroups`, interface blocks.
- Matrices: an HLSL matrix holds the transposed GLSL matrix (GLSL `matCxR`
  is HLSL `floatCxR`). `row_major` in cbuffers. Matrix products become
  `mul(b, a)`. Constructors from columns and indexing need no change.
- Uniform blocks: `cbuffer <name> : register(b<n>)` with one member per
  block member, named `<inst>_<member>`, at `packoffset(c<k>.<comp>)` (std140
  offsets).
- Textures: `Texture2D<float4> <name> : register(t<n>)` (`int4`, `uint4` for
  sint/uint), `TextureCube`, `Texture3D`, `Texture2DArray`, `Texture2DMS`.
  Samplers: `SamplerState`, or `SamplerComparisonState` for comparison
  samplers, `register(s<n>)`. Sampling: `Sample`, `SampleBias`,
  `SampleLevel`, `SampleGrad`, `SampleCmp`, `SampleCmpLevelZero`, `Load`,
  `Gather<Comp>`, `GatherCmp`; sizes with `GetDimensions` in a block.
- Storage buffers: `ByteAddressBuffer` (readonly, `t<n>`) or
  `RWByteAddressBuffer` (`u<n>`). Access paths become byte offsets (std430
  `Offset`, `ArrayStride`, `MatrixStride`). Scalars, vectors and matrices use
  `Load<N>`/`Store<N>` with `asfloat`/`asint`/`asuint`; structs and arrays
  are copied one member at a time. `.length()` uses `GetDimensions`. Atomics:
  `<buf>.Interlocked<Op>(offset, value, result)`.
- Storage images: `RWTexture2D<T> <name> : register(u<n>)`, `T` with the
  component count of the format; `img[coord]` for load and store.
- Stage IO: `struct skcc_input` (parameter `stage_input`) and
  `struct skcc_output` (local `stage_output`, zero at the start, returned at
  each return). Members ordered by location, built-ins last. The interface
  variables are named `stage_input.<name>` and `stage_output.<name>`.
  Vertex inputs and varyings: `TEXCOORD<location>`. `gl_Position`:
  `SV_Position`. Fragment outputs: `SV_Target<location>`. `gl_FragCoord`:
  `SV_Position` with `w = 1.0 / w` at the start. `gl_VertexIndex`:
  `SV_VertexID`, `gl_InstanceIndex`: `SV_InstanceID` (uint, read as
  `int(...)`). `gl_FrontFacing`: `SV_IsFrontFace`. `gl_FragDepth`:
  `SV_Depth`. `gl_SampleMaskIn` and `gl_SampleMask`: `SV_Coverage`, through
  local `int[1]` arrays. Compute ids: `SV_DispatchThreadID`,
  `SV_GroupThreadID`, `SV_GroupID`, `SV_GroupIndex`.
- `gl_PointSize`: not written (point size compat, as sokol-shdc).
- Constant arrays and structs: `static const` globals with brace
  initializers. Array and struct constructors: one assignment per element.
- GLSL functions without an HLSL equivalent: `mod` (`a - b * floor(a / b)`),
  `sign` (float: `floatN(sign(x))`), pack/unpack functions (integer math),
  `outerProduct`.
- Entry point `main`, `[numthreads(x, y, z)]` for compute,
  `[earlydepthstencil]` for `early_fragment_tests`.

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
