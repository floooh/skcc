# Backends

LLM maintained.

Each text backend reads one optimized SPIR-V module (one stage) plus the
reflection data, and writes source text. Reference behaviour: sokol-shdc
`spirvcross.cc` (SPIRV-Cross options) and `wgsl.cc` (Tint). The output does
not have to match their text, but the interface (names, bind slots,
semantics) must match, because sokol_gfx.h depends on it. Backends take
all bind numbers (registers, buffer indices, groups, sets, bindings) from
the reflection data (`spirv/slots`); they don't compute them.

Module `back/back`, entry `back_gen()`: runs the backend of one slang for
one stage module. `back_gen()` and each backend entry (`glsl_gen()`,
`hlsl_gen()`, `msl_gen()`, `wgsl_gen()`, `spirv_vk_gen()`) return a
`back_res_t`: the source text (SPIR-V: the binary as bytes) and `ok`
(false: errors are reported).

## Shared rules (`back/textgen`)

`back/textgen` holds the parts that all text backends share: lookups in
the module, names, expression strings, and the function body walker.
Also the parts that differ only in names or literal forms: the
GLSL.std.450 table (a function name per target, GLSL versions), literals
(`tg_lits_t`: suffixes, `INT_MIN`, NaN/Inf form, `FLT_MAX` form), constants, the stage IO
variable walker, atomics, "not supported" errors and resource names.
Backends keep only their own syntax. A
backend gives hooks (`expr`, `constant`, `stmt`, `decl`, `kind`,
`before_return`) and target options (`tg_opts_t`: target name, `discard`
statement, `switch_no_fallthrough`, `array_copy`, `keep_member_names`) in
the `tg_desc_t` of `tg_init()`, and writes the declarations itself. Lookups
that can fail return a result with `ok` (`tg_deco()`, `tg_const_u32()`,
`tg_common_expr()`, `tg_constant()`, `tg_ext_call()`).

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
  - Nesting: the walker recurses once per nested statement body (if,
    else, loop, switch case, copied continue block). More than 256 nested
    bodies (`TG_MAX_NESTING`) or 64 nested loops and switches
    (`TG_MAX_SCOPES`) are an error "control flow nesting is too deep in
    function '<name>' (more than 256 nested statement bodies, inlined calls
    included)" (or "... more than 64 nested loops and switches ...") at the
    definition of the function (`spv_func_t.loc`, set by `spirv/lower`;
    the snippet location when it is not known). The SPIR-V has no
    locations of statements; after inlining the function is the one with
    the inlined code (inlining can nest deeper than the parser allows,
    `03-glsl-language.md`; early returns in inlined functions become loops).
    One error per generator run. Statements one after the other are a loop,
    not a recursion; a walk that comes to more blocks than the function
    has is an internal error (a branch cycle).
- Expression forwarding: each result has a kind (pure, load, side effect,
  inline, custom).
  - A pure result or a load used once in the same block is written at its
    use. A load is not moved over a memory write (store, image store,
    barrier, call or other side effect).
  - Pointers (access chains) and opaque values are always written inline.
  - With `opts.array_copy` (MSL) array values are copied one element at a time
    (`tg_assign`, `tg_decl_init`). The `packed` hook marks packed vector
    members; their components are written as `[k]`.
  - All other results get a temporary named `_<id>`. A temporary used in
    another block is declared at the top of the function.
  - Depth limit: the depth of a forwarded or inline value is 1 + the
    largest depth of its forwarded and inline operands (other operands,
    constants and temporaries count 0). A forwarded value with a depth
    above 256 (`TG_MAX_EXPR_DEPTH`) is not forwarded: it gets a temporary
    as above (same name, declaration and place) and depth 0. So one
    statement has at most 256 levels of forwarded values below its own
    value (pointer and opaque values are always inline; their chains
    follow the type nesting, at most 64 levels). The depth comes from
    the SPIR-V operands in block order, not from the backend's writer,
    so it is the same for all text backends (only the kinds of the
    backends differ). An expression below the limit does not change.
  - The analysis resets the per id state only for the ids that the
    function defines or uses, not for all ids of the module (linear time
    with many functions).
- Names: `OpName` names. Runs of `__` become `_` (reserved in GLSL).
  Names that collide with target keywords, type names or built-in
  function names (all locals, also the inlined ones, are declared at the
  top of the function, so such a local would hide the function in the
  whole function; the backends also write calls that the input does not
  have, e.g. `floor` for HLSL `mod`), or start with `gl_`, get a `_`
  suffix. The reserved hook of each backend has these words: GLSL the
  SPIRV-Cross list of `spirv/lower` and the rest of the GLSL built-in
  functions, HLSL the keywords and all intrinsic functions, MSL and WGSL
  the keywords and the built-in functions, MSL also the Metal macros and
  names of the SPIRV-Cross list (`FLT_MAX`, `INFINITY`, `M_PI_F`, `assert`,
  ...), WGSL also the address spaces, access modes, texel formats and
  `_`; sorted lists use a binary search (`tg_sorted_has()`). Struct member names can't hide a function:
  the optional `reserved_member` hook is used for them (HLSL: keywords and
  type names only, so a member `dst` stays `dst`, as in sokol-shdc).
  Duplicate names get a `_<id>` suffix, and
  `_<id>_<k>` (k = 1, 2, ...) when that name is used too; never a
  temporary name `_<n>`. The used names are a `base/map` set
  (`tg_name_used()`, `tg_use_name()`), the first `OpName` of each id and
  the first non-empty `OpMemberName` of each member are indexed once in
  `tg_init()`: no name lookup scans a list that grows with the input.
  Interface and resource names never change (reflection uses them),
  except where a rule below says so. MSL and WGSL bind resources by slot only: a resource variable
  (uniform block instance, storage buffer, texture, sampler, storage
  image) with a reserved name gets a unique name (`tg_fix_resource_names()`). GLSL keeps all struct member names (`opts.keep_member_names`): they
  are valid in the input, and sokol_gfx GL finds uniform members by name.
- `discard` and a top-level `OpUnreachable` in an entry point that returns
  an output struct (HLSL, MSL, WGSL) are followed by `return <out>;`.
- Float literals: shortest form that reads back to the same `float`, always
  with a `.` or exponent. WGSL writes `FLT_MAX` as `0x1.fffffep+127f`
  (Tint reads the shortest form `3.4028235e+38f` as infinity). Integer literals: `u` suffix for uint where the
  target needs it.
- GLSL.std.450 geometric functions on scalars (`tg_scalar_geometric()`):
  HLSL, MSL and WGSL have no scalar `normalize`, `reflect`, `refract` and
  `faceforward`, MSL also no scalar `length` and `distance`. They become
  `sign(x)` (HLSL `float(sign(x))`), `I - 2.0 * N * I * N`, the `refract`
  formula with `k < 0.0 ? 0.0 : ...` (WGSL `select`), `Nref * I < 0.0 ? N : -N`,
  MSL `abs(x)` and `abs(a - b)`.
- Depth textures (sample type depth, from `@image_sample_type` or from use
  with a comparison sampler, `tg_depth_texture()`) are depth types in MSL
  and WGSL. Their non-comparison lookups return a scalar; the backends make
  the GLSL `vec4`: MSL `float4(x)`, WGSL `vec4f(x, 0.0f, 0.0f, 0.0f)`.
  `textureGather` on a depth texture has no component argument; a
  component other than 0 is an error.
- MSL and WGSL stage IO: matrix and array vertex inputs, array fragment
  outputs and matrix and array varyings are an error (sokol-shdc flattens
  them, skcc does not; `tg_io_matrix_or_array()`).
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
- Features that the version does not have (`textureGather` before
  400/310es, arrays of arrays before 430/310es, double, 64-bit integers,
  ...) are an error "`<feature>` is not supported by `<slang>`", once per
  feature. Runtime features (compute, storage buffers and images, MSAA
  textures, dual-source blending, see `03-glsl-language.md`) give the same
  text as a warning (`tg_runtime_feature`). The backend checks them before
  it writes any code; when one is missing, all version checks in the
  shader only warn (`tg_t.lenient`). HLSL: the same for hlsl4.
- Uniform blocks become plain uniforms. A block whose members all have
  base type float (or all signed int) is flattened to `uniform vec4 <name>[N]`
  (`ivec4` for int). A member access becomes a byte offset: constant
  offsets give `n[i].xy` swizzles, dynamic indices count in vec4 units.
  Matrices become `matN(n[i], n[i+1], ...)`. Row-major matrices are an
  error. Other blocks become `struct <block> { ... }; uniform <block> <inst>;`
  (`<inst>.<member>` reflection names, see `08-output-formats.md`).
- Textures and samplers become one combined `uniform sampler2D <tex>_<smp>`
  per used pair. Shadow pairs use `sampler2DShadow` etc. Depth-compare
  coordinates use only the components the image type needs. A combined
  name that is the name of another variable (for example a varying
  `tex_smp`) is an error, as in sokol-shdc.
- Cube and 2D array shadow lookups with an explicit LOD (vertex and compute
  shaders, where `texture()` has LOD 0) have no `textureLod` form: LOD 0
  becomes `textureGrad` with zero gradients, another LOD is an error.
- Functions with texture or sampler parameters that the inliner does not
  remove (or with `--x-no-opt`) are an error, reported once per shader.
- Vertex inputs: `layout(location = N) in`. Varyings: 410/430/310es use
  `layout(location = N)`. 300es varyings have no location and match by
  name; the program linking check makes the vertex output and fragment
  input names equal, so no renaming is needed.
- Fragment outputs: `layout(location = N) out`.
- Storage buffers (430, 310es): `layout(binding = N, std430) [readonly] buffer`.
- Storage images (430, 310es compute): `layout(binding = N, <format>) [writeonly] uniform image2D`.
  `writeonly` comes from the reflection: an image that the shader never
  reads is `writeonly` (as sokol-shdc, see `06-reflection.md`). An image
  that the shader never writes is an error.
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
  `textureGather`, no fine/coarse derivatives, no `gl_SampleID`, no
  `gl_SampleMask` and `gl_SampleMaskIn` (`SV_Coverage`).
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
  component count of the format (SPIRV-Cross: `r11f_g11f_b10f` has 3,
  other formats by their `r`/`rg`/`rgb(a)` prefix), with `unorm` or `snorm`
  for the normalized formats (`RWTexture2D<unorm float4>`); `img[coord]` for load
  and store, a load fills the missing components with 0 and alpha 1.
- Stage IO: `struct skcc_input` (parameter `stage_input`) and
  `struct skcc_output` (local `stage_output`, zero at the start, returned at
  each return). Members ordered by location, built-ins last. The interface
  variables are named `stage_input.<name>` and `stage_output.<name>`.
  Vertex inputs and varyings: `TEXCOORD<location>`. A matrix vertex input
  is one vector member per GLSL column,
  `<name>_<column> : TEXCOORD<location + column>` (the locations of the
  columns, as sokol_gfx feeds them), and the prologue makes the local
  `<matrix type> <name> = <matrix type>(stage_input.<name>_0, ...)`: the
  columns become the rows of the HLSL matrix. A matrix in the input
  signature would get them as columns (`column_major`), the transposed
  matrix. An array of matrices (also an array of arrays) is split the same
  way, one member `<name>_<index>..._<column>` per column of each element
  with the next location (the GLSL locations of the columns), and the local
  array gets a brace initializer:
  `float4x4 ms[2] = { float4x4(stage_input.ms_0_0, ...), float4x4(...) };`.
  The reflection has one attribute at the first location (as sokol-shdc,
  which rejects arrays of matrices for HLSL). Arrays of vectors and scalars
  stay arrays (`float3 va[2] : TEXCOORD<location>`, one register per
  element). Matrix varyings stay matrices (the same layout on both sides).
  `gl_Position`:
  `SV_Position`. Fragment outputs: `SV_Target<location + index>`
  (dual-source blending: `Index` 1 is `SV_Target1`). `gl_FragCoord`:
  `SV_Position` with `w = 1.0 / w` at the start. `gl_VertexIndex`:
  `SV_VertexID`, `gl_InstanceIndex`: `SV_InstanceID` (uint, read as
  `int(...)`). `gl_FrontFacing`: `SV_IsFrontFace`. `gl_FragDepth`:
  `SV_Depth`. `gl_SampleMaskIn` and `gl_SampleMask`: `SV_Coverage`, through
  local `int[1]` arrays. Compute ids: `SV_DispatchThreadID`,
  `SV_GroupThreadID`, `SV_GroupID`, `SV_GroupIndex`.
- `gl_PointSize`: not written (point size compat, as sokol-shdc).
- Constant arrays and structs: `static const` globals with brace
  initializers, only the ones that are written by name (`tg_mod_t.used`:
  used by a function instruction or the initializer of a used global
  variable; a nested constant is part of its parent's initializer). Array
  and struct constructors: one assignment per element. An unused atomic
  result keeps its `result` variable (some `Interlocked<Op>` forms need
  it; HLSL compilers do not warn, as SPIRV-Cross).
- GLSL functions without an HLSL equivalent: `mod` (`a - b * floor(a / b)`),
  `sign` (float: `floatN(sign(x))`), pack/unpack functions (integer math),
  `outerProduct`.
- Entry point `main`, `[numthreads(x, y, z)]` for compute,
  `[earlydepthstencil]` for `early_fragment_tests`.

## MSL (metal_macos, metal_ios, metal_sim)

Module `back/msl`, entry `msl_gen()`. Needs the optimizer output (one
function).

- `#include <metal_stdlib>`, `#include <simd/simd.h>`, `using namespace metal;`.
  MSL 1.2 features (SPIRV-Cross default, as sokol-shdc). Dual-source
  blending (`[[color(0), index(1)]]`) needs MSL 2.0 on iOS. metal_ios and
  metal_sim produce the same text as metal_macos.
- Not supported (error): `double`, 64-bit integers, `inverse`,
  `interpolateAt*`, `textureQueryLod`, `gl_SamplePosition`,
  `gl_HelperInvocation`, `gl_PrimitiveID`, image atomics, `.length()` of
  storage buffer arrays, row_major matrices in buffers, buffer layouts that
  MSL types can't express (for example std140 float arrays, `mat2` with a
  16-byte column stride, bool members), interface blocks, matrix and array
  stage IO (see the shared rules). metal_macos (MSL before 2.3): shadow
  lookups with a bias, with gradients or with a LOD other than 0
  (`sample_compare` takes only `level(0)` there; a zero bias or gradient is
  dropped, a zero LOD becomes `level(0.0)`).
- Entry point `main0`: `vertex`, `fragment` or `kernel`;
  `[[early_fragment_tests]]` before `fragment` for `early_fragment_tests`.
  Parameters in this order: `main0_in in [[stage_in]]`, uniform blocks,
  storage buffers, textures, storage images, samplers, built-in inputs.
- Stage IO: `struct main0_in` and `struct main0_out` (local `out`, `{}` at
  the start, returned at each return), members ordered by location,
  built-ins last. Interface variables are `in.<name>` and `out.<name>`.
  Vertex inputs `[[attribute(N)]]`, varyings `[[user(locnN)]]`, fragment
  outputs `[[color(N)]]` (`index(1)` for dual-source). Fragment inputs get
  `flat`, `center_no_perspective`, `centroid_perspective`,
  `centroid_no_perspective`, `sample_perspective` or `sample_no_perspective`.
- Built-in outputs in `main0_out`: `gl_Position [[position]]`,
  `gl_PointSize [[point_size]]`, `gl_FragDepth [[depth(any)]]`,
  `gl_SampleMask [[sample_mask]]` (uint; through a local `int[1]` array).
  Built-in inputs are parameters: `[[position]]` (`gl_FragCoord`, no
  fixup: Metal gives `1/w`), `[[vertex_id]]`, `[[instance_id]]`,
  `[[sample_id]]` (uint, read as `int(...)`), `[[front_facing]]`,
  `[[point_coord]]`, `[[sample_mask]]` (`gl_SampleMaskIn_param`, copied to a
  local `int[1]` array), compute: `[[thread_position_in_grid]]`,
  `[[thread_position_in_threadgroup]]`, `[[threadgroup_position_in_grid]]`,
  `[[thread_index_in_threadgroup]]`, `[[threadgroups_per_grid]]`.
- Uniform blocks: `constant <Block>& <inst> [[buffer(n)]]`.
  Storage buffers: `device <Block>& <inst> [[buffer(n)]]` (`const device`
  when readonly), the runtime array as `[1]`.
- Buffer structs (types with `Offset` decorations) get the SPIR-V layout: a
  `vec3` followed by a member less than 16 bytes later becomes
  `packed_float3`; a gap becomes `char _pad<i>[n]`; a struct in an array
  with a larger `ArrayStride` gets padding at the end. Packed members are
  read as `float3(...)` and their components as `[k]` (no swizzles on
  packed vectors in MSL 1.2).
- Textures: `texture2d<T>`, `texturecube<T>`, `texture3d<T>`,
  `texture2d_array<T>`, `texture2d_ms<T>` (`T` float, int or uint), depth
  sample type `depth2d<float>`, `depthcube`, `depth2d_array`, `depth2d_ms`;
  `[[texture(n)]]`. Samplers: `sampler [[sampler(n)]]`.
  Sampling: `sample(smp, coord[, layer][, bias()|level()|gradient2d()][, offset])`,
  array layers as `uint(round(c.z))`, `sample_compare`, `gather(smp, coord,
  offset, component::<c>)`, `gather_compare`, `read(uint2(c), lod)` for
  `texelFetch`, sizes with `get_width(lod)` etc. Non-comparison lookups of
  depth textures are `float4(...)` (see the shared rules).
- Storage images: `texture2d<T, access::write|read_write>`
  (reflection `writeonly`: write, else read_write; read_write needs
  read-write texture tier 2 for most formats), `read(uint2(c))`,
  `write(v, uint2(c))`.
- Arrays are not assignable: array values are copied one element at a time
  (`tg_assign`). Constant arrays and structs are program scope `constant`
  values, only the ones that are written by name (as HLSL: no unused
  constants, `-Wunused-const-variable`). Private globals and `shared` variables are locals of `main0`
  (`threadgroup` for shared).
- Matrices: same as GLSL (column-major, `*` unchanged).
- Compute: `threadgroup_barrier(mem_flags::...)` for `barrier()` and the
  memory barriers. Atomics: `atomic_fetch_<op>_explicit((device|threadgroup
  atomic_int|atomic_uint*)&<lvalue>, v, memory_order_relaxed)`, a statement
  when the result is not used (`tg_custom_side`, no unused temporary,
  `-Wunused-variable`); `atomicCompSwap` is a loop over
  `atomic_compare_exchange_weak_explicit`.
- GLSL functions without an MSL equivalent: `mod`, `radians`, `degrees`,
  integer `sign`, `findLSB`/`findMSB` (`ctz`/`clz` with `select`),
  `packHalf2x16`/`unpackHalf2x16` (`as_type` and `half2`), `outerProduct`.

## WGSL

Module `back/wgsl`, entry `wgsl_gen()`. Needs the optimizer output (one
function).

- First line `diagnostic(off, derivative_uniformity);`, then
  `enable dual_source_blending;` when a fragment output has `Index` 1.
- Not supported (error): `double`, 64-bit integers, `inverse`,
  `interpolateAt*`, `textureQueryLod`, image atomics, sampling integer
  textures, `texelFetchOffset` on array textures, barriers outside compute
  shaders, row_major matrices, buffer layouts WGSL can't express (array or
  matrix strides other than the WGSL ones, members before the WGSL
  alignment), copies of values with atomic members, interface blocks,
  storage image formats without a WGSL name, built-ins without a WGSL form
  (for example `gl_PointCoord`, `gl_SamplePosition`), infinity and NaN
  constants (WGSL has no form for them), matrix and array stage IO (see the
  shared rules), shadow lookups with a bias, with gradients or with a LOD
  other than 0, depth texture lookups with a bias or with gradients (a zero
  bias or gradient is dropped, a zero LOD becomes the `Level` form).
- Bind groups and bindings come from the reflection fields `bind.wgsl_group`
  and `bind.wgsl_binding` (see `06-reflection.md`). Uniform blocks
  `var<uniform>`, storage buffers `var<storage, read>` (readonly) or
  `var<storage, read_write>`, textures `texture_2d<f32|i32|u32>`,
  `texture_cube`, `texture_3d`, `texture_2d_array`,
  `texture_multisampled_2d`, depth sample type `texture_depth_*`, samplers
  `sampler` or `sampler_comparison`, storage images
  `texture_storage_<dim><format, write|read_write>`: `write` for the
  reflection `writeonly` (also an image that is never read), else
  `read_write`. The access must
  match the bind group layout, and sokol_gfx makes it `read-write` for each
  storage image that is not writeonly (`read` fails pipeline creation).
  WebGPU allows `read-write` only for `r32float`, `r32sint` and `r32uint`
  without the `texture-formats-tier2` feature.
- Structs: members `name : T,`; a gap before a member becomes `@size(n)`
  on the member before it. Members and variables used by atomic functions
  get the type `atomic<i32|u32>` (pre-scan); plain loads and stores of them
  become `atomicLoad`/`atomicStore`.
- Entry point `main`: `@vertex`, `@fragment`,
  `@compute @workgroup_size(x, y, z)`. Inputs are the members of
  `struct skcc_in` (parameter `stage_in`), outputs the members of
  `struct skcc_out` (local `stage_out`, returned at each return). Vertex
  inputs and varyings `@location(N)`; integer and `flat` varyings
  `@interpolate(flat)`, else `linear`, `perspective, centroid`,
  `perspective, sample` and so on. Fragment outputs `@location(N)`
  (dual-source: both location 0 outputs get `@blend_src(<index>)`, a
  missing `Index` is 0). A vertex shader without a position
  output gets `@builtin(position)`. `gl_PointSize` stores are removed.
- Built-ins `@builtin(...)`: `position`, `frag_depth`, `vertex_index`,
  `instance_index`, `front_facing`, `sample_index`, `sample_mask`,
  `global_invocation_id`, `local_invocation_id`, `local_invocation_index`,
  `workgroup_id`, `num_workgroups`. The `u32` index built-ins are read as
  `i32(...)`.
- Strict expressions: all conversions explicit; operands of different
  signedness get `bitcast`; shift amounts are `u32`; bitwise operands and
  `&&`/`||` mixes get parentheses; vector logical operators are `&` and
  `|`; unsigned negate is `0u - x`. `?:` becomes `select()`; a select of
  arrays or structs becomes `if`/`else`. `isnan`/`isinf` test the bits.
  `modf`/`frexp` read `.fract`, `.whole` and `.exp` of the result struct.
- Constant arrays and structs are module scope `const` values, only the
  ones that are written by name (as HLSL); a `var<private>` with such an
  initializer names the `const`. Private globals are `var<private>`,
  `shared` variables `var<workgroup>`. An unused atomic result is a
  statement (`atomicAdd(&p, v);`, as MSL), not a `var`.
- `switch` gets a `default`. Fallthrough: the case body is duplicated.
- Textures: `textureSample`, `textureSampleBias`, `textureSampleLevel`,
  `textureSampleGrad`, `textureSampleCompare(Level)`, `textureGather(comp,
  t, s, c)`, `textureGatherCompare`, `textureLoad`, `textureStore`,
  `textureDimensions`, `textureNumLevels`, `textureNumLayers`,
  `textureNumSamples`. Array layers are `i32(round(c.z))`. Depth textures:
  the level of `textureSampleLevel` is an `i32`, non-comparison lookups are
  `vec4f(..., 0.0f, 0.0f, 0.0f)` (see the shared rules).
- Matrices: same as GLSL.

## SPIR-V (spirv_vk)

Module `back/spirv_vk`, entry `spirv_vk_gen()`.

- The optimized stage module as a binary word stream (`spv_write()`), as
  bytes. The input is Vulkan GLSL (`gl_VertexIndex`, `gl_InstanceIndex`);
  no `SOKOL_*` family define and no option tags apply (same as sokol-shdc).
- The `DescriptorSet` and `Binding` decorations of each resource variable
  get `bind.spirv_set` and `bind.spirv_binding` from the reflection data. The writer
  patches the word stream; the stage module is shared with the other
  targets and stays unchanged. A resource without both decorations is an
  internal error.
- Unused resources: the optimizer removes them. With `--x-no-opt` they stay
  with their GLSL bindings (not used by the shader).
- SPIR-V 1.0, entry point `main`. sokol-shdc makes SPIR-V 1.4 through
  SPIRV-Cross and glslang; the bytes differ, the interface is the same.
- Oracle: `spirv-val --target-env vulkan1.0`.

## Bytecode (`--bytecode`, `src/driver/bytecode.c`, `back_bytecode()`)

Command line tool only (it runs external programs), not in `skcc.h`.


As sokol-shdc (`src/shdc/bytecode.cc`), after the backends. The output
writers get the result in `out_desc_t.bytecode` (`08-output-formats.md`).

- macOS host, `metal_macos` and `metal_ios` (not `metal_sim`): write
  `<tmpdir>/<output file name>_<slang>_<snippet>.metal`, run
  `xcrun --sdk macosx|iphoneos metal -arch air64 -emit-llvm -ffast-math -c`
  with `-mmacosx-version-min=10.11 -std=macos-metal1.2` or
  `-miphoneos-version-min=9.0 -std=ios-metal2.0`, then `xcrun metallib`,
  read the `.metallib` and remove the temporary files (sokol-shdc keeps
  them). `tmpdir` is `--tmpdir` or the output directory.
- Windows host, `hlsl4` and `hlsl5`: `D3DCompile` from
  `d3dcompiler_47.dll`, entry `main`, target as `d3d11_target`, flags
  `D3DCOMPILE_PACK_MATRIX_COLUMN_MAJOR | D3DCOMPILE_OPTIMIZATION_LEVEL3`.
- Compiler errors (`file:line:col: error: msg`, `file:line:col: fatal error: msg`,
  `file(line,col): error X: msg`) become skcc errors at the snippet, exit
  code 10 (sokol-shdc does not see `fatal error` lines as errors). Tool warnings are
  dropped (skcc's own code is expected to compile cleanly).
- A tool that does not run (no Xcode, no DLL) gives one warning per
  slang, and the output has source code for that slang, as sokol-shdc.
- Other targets and other hosts: source code, no warning.
