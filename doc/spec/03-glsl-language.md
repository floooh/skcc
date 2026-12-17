# GLSL language

LLM maintained.

## Scope

The front end accepts the complete Vulkan-flavoured GLSL 4.50 language:
the OpenGL Shading Language 4.50 specification with the changes of
`GL_KHR_vulkan_glsl`, as glslang compiles it with `EShClientVulkan`
(the sokol-shdc setup). This is the full language, not only the subset the
sokol samples use.

- Shader stages: vertex, fragment, compute. These are the stages of
  sokol_gfx and of the input format (`@vs`, `@fs`, `@cs`). Tessellation and
  geometry stages are out of scope.
- Extensions: only the extensions that are core in GLSL 4.50 (see
  Preprocessor). Other extensions are out of scope until a spec change adds them.
  Candidate: `GL_ARB_gpu_shader_int64` (used by the sokol-tools test
  `compute_int64.glsl`, accepted by sokol-shdc). Until it is added, that
  file gives the error `extension 'GL_ARB_gpu_shader_int64' is not supported`.
- Behaviour reference: the GLSL 4.50 specification, the `GL_KHR_vulkan_glsl`
  specification, and glslang for unclear cases.

The language check (`front/sema`) and the sokol-shdc rules are separate:

1. `front/sema` accepts every valid Vulkan GLSL 4.50 program and rejects
   invalid ones with errors like glslang.
2. The sokol-shdc rules (resource types, bind slot ranges, uniform block
   member types, no combined image samplers as uniforms, ...) are checked on
   the reflection data (`spirv/reflect`, see `06-reflection.md`).
3. A backend that can not express a valid feature in its target language
   (for example `double` in WGSL or MSL) gives the error
   `<feature> is not supported by <slang>`. Never wrong code.
   Exception: features that sokol_gfx checks at runtime with feature flags
   (compute shaders, storage buffers and images, multisampled textures,
   dual-source blending) give a warning, and the code is written anyway, as
   sokol-shdc does. sokol-samples compiles such shaders for targets without
   the feature (for example glsl410 on macOS) and never creates them there.

## Preprocessor (`front/pp`)

- Everything in GLSL 4.50 section 3.3: `#define` (object-like and
  function-like), `#undef`, `#if`, `#ifdef`, `#ifndef`, `#elif`, `#else`,
  `#endif`, `defined`, `#error`, `#pragma`, `#extension`, `#line`, the null
  directive `#`, and `##` token pasting (glslang accepts `##` for desktop GLSL).
- `#` stringizing does not exist in GLSL: error.
- `##` follows the C rule: the operands are not macro-expanded, the other
  arguments are expanded before substitution. glslang differs when an
  argument that is expanded one level up holds several tokens (its test
  `cppMerge.frag` pastes `imag ## e1 D` to `image1D`, skcc gives `image1 D`).
  An empty argument is a placemarker (C rule): `#define F(x, y) a x ## y`
  gives `a b` for `F(, b)` (not `ab`); an empty right operand leaves the
  left one, two empty operands give nothing (glslang rejects an empty
  left operand: "'##' : unexpected location").
- `#version`: error "#version is not allowed (skcc sets the GLSL version
  of the output)" (same as sokol-shdc, where glslang rejects a `#version`
  that is not first).
- `#include`: error "#include is not allowed (use @include)".
- `#line N` and `#line N S`: change the line number of the next line and
  the source string number (`__FILE__`). Diagnostics use the new line number.
  N and S are at most 2^30 (error "#line number is too large (max
  1073741824)"); with the input size limit (`02-input-format.md`) line
  numbers stay below `INT_MAX`.
- `#extension name : behavior` (`require`, `enable`, `warn`, `disable`;
  `all` only with `warn` or `disable`): extensions that are core in 4.50 are
  accepted without a message. An unknown extension with `require` is an
  error, with `enable`, `warn` and `disable` a warning (as glslang).
- Predefined macros: `__LINE__`, `__FILE__`, `__VERSION__` (450),
  `GL_core_profile` (1), `VULKAN` (100), and `<extension> 1` for each core
  4.50 extension in the list in `front/pp.c`. All are defined for
  `defined`, `#ifdef` and `#ifndef` (also `__LINE__` and `__FILE__`, as in C).
- Macro names starting with `GL_` are reserved (error). `__` in a macro name
  is allowed (glslang only warns).
- `#if` expressions: integer arithmetic in 64 bits, as in the C preprocessor.
  Overflow is defined: `+`, `-`, `*`, unary `-` and integer literals wrap
  around (two's complement), `INT64_MIN / -1` is `INT64_MIN` and
  `INT64_MIN % -1` is 0 (glslang, with 32-bit values, gives 0 for both),
  shift amounts are taken modulo 64 (also negative amounts), `>>` is an
  arithmetic shift. Division by zero is an error ("division by zero in #if").
- Limits: macro expansion depth 256 (error "macro expansion too deep"),
  `#if` nesting 64 (error "#if nesting too deep"), nesting of `(`, unary
  operators and `?:` in an `#if` expression 256 (the parser limit, error
  "#if expression nesting too deep"). An error in a macro expansion is
  reported once. A failed `#if`, `#ifdef`, `#ifndef` or `#elif` (bad
  expression or arguments) and an `#if` above the nesting limit take no
  branch up to the matching `#endif`, with no follow-up error.

## Lexical rules (`front/lex`)

- All GLSL 4.50 tokens, literals with `u`/`U`, `f`/`F` and `lf`/`LF` suffixes,
  decimal, octal and hex integers, line continuation. `front/sema` reads
  the integer values: a hex literal without digits (`0x`) is an error
  ("hexadecimal literal '0x' has no digits", glslang: "bad digit in
  hexadecimal literal").
- Line continuation (backslash and newline, also backslash and `\r\n`) is
  removed before tokens are made, as in glslang and C: also inside a
  token (`fl\<newline>oat` is `float`), a number and a comment (a `//`
  comment that ends with a backslash continues on the next line). Tokens
  after it keep the line and column of their physical line.
- Reserved words of GLSL 4.50 section 3.6 (`asm`, `class`, `union`,
  `enum`, `typedef`, `template`, `this`, `goto`, `inline`, `noinline`,
  `public`, `static`, `extern`, `external`, `interface`, `long`, `short`,
  `half`, `fixed`, `unsigned`, `superp`, `input`, `output`, `hvec2-4`,
  `fvec2-4`, `sampler3DRect`, `filter`, `sizeof`, `cast`, `namespace`,
  `using`, `common`, `partition`, `active`, `resource`): error when used.
- Removed in Vulkan or core profile: `subroutine`, `attribute`, `varying`,
  `atomic_uint`: error with a clear message.

## Syntax (`front/parse`)

The complete grammar of GLSL 4.50 section 9, for function scope and
global scope:

- Declarations: variables with several declarators and initializers,
  initializer lists `{ ... }` (with a trailing comma), arrays of arrays,
  arrays on the type or on the declarator (`float[2] a[3]`), unsized arrays.
- Struct specifiers: named, anonymous, embedded in a declaration
  (`struct S { ... } s;`), at global and function scope. Struct names are
  scoped: a variable in an inner scope can hide a struct name.
- Interface blocks: `uniform`, `buffer`, `in`, `out` with layout and memory
  qualifiers, instance names and instance arrays.
- Default declarations: `layout(...) in;`, `layout(...) uniform;`,
  `layout(...) buffer;`, `layout(...) out;`.
- Qualifier-only redeclarations: `invariant gl_Position;`, `precise x;`.
- Redeclaration of built-in blocks (`out gl_PerVertex { ... };`).
- Functions: prototypes, definitions, overloads, `void` parameter lists,
  array return types, `in`/`out`/`inout`/`const` and memory qualifiers on
  parameters.
- `precision` statements.
- Statements: all of section 6, including declarations as conditions in
  `while` and `for` (`while (bool b = f())`), `switch` with fallthrough,
  `case` and `default` labels anywhere in the switch body.
- Expressions: all operators including the comma operator, constructors of
  all types including array constructors (`float[3](...)`, `float[](...)`),
  `.length()` on arrays, vectors and matrices, swizzles.

Nesting limit: 256 levels (`PARSE_MAX_DEPTH`, error "nesting too deep").
Each nested statement, parenthesis, call or constructor argument list,
array dimension, struct specifier, initializer list, unary operator,
`?:` and assignment counts a level, and so does each operator of a
left-deep chain (binary operators, the comma operator, postfix `[]`, `.`,
`++`, `--`). So the AST height is below the limit and the recursive
passes over the AST (sema, lower, the AST dump) have a bounded C stack
(about 0.5 MB at the limit in a debug build). After this error the
parser skips the rest of the snippet without more errors.

The text backends do not work on the AST but on the optimized SPIR-V,
where inlining can make values and control flow nest deeper than the
source. Their own limits keep their C stack bounded (`07-backends.md`,
shared rules):

- Expressions: the expression writer recurses once per value that is
  forwarded into the expression of its user. A forwarded value nests at
  most 64 levels deep (`TG_MAX_EXPR_DEPTH`); a deeper value gets a
  temporary, so a long chain of non-constant values (e.g. 160000
  statements `v += 1.0;`, or a long call chain on a non-constant input
  after inlining) becomes statements of at most 64 levels each. The
  limit keeps the recursion of the expression writers in the 1 MB
  stack of a Windows thread, also in an MSVC debug build.
  This is not an error, and the output of shorter chains does not
  change. Measured in a debug build (arm64): 0.8 to 1.8 KB of C stack per
  level, at most about 0.47 MB at the limit.
- Statements: nested statement bodies (if, else, loop, switch case) nest
  at most 256 levels (`TG_MAX_NESTING`, error "control flow nesting is
  too deep in function '<name>' (...)", about 0.33 KB of C stack per level
  in a debug build); loops and switches at most 64 (`TG_MAX_SCOPES`, the
  same error). Statements one after the other do not recurse.

SPIR-V output (`spirv_vk`) has none of these limits.

Qualifiers: all storage, auxiliary (`centroid`, `sample`, `patch`),
interpolation, parameter, precision, variance (`invariant`), `precise` and
memory qualifiers. All layout qualifiers of section 4.4 for the supported
stages plus `GL_KHR_vulkan_glsl` (`set`, `binding`, `push_constant`,
`input_attachment_index`, `constant_id`, `local_size_x_id`, ...). Layout
values are constant expressions (they can use `const` variables and macros).

## Types (`front/types`)

All GLSL 4.50 types with the Vulkan changes:

- Scalars, vectors, matrices: `bool`, `int`, `uint`, `float`, `double` and
  their vector and matrix forms (`dvec*`, `dmat*`).
- Opaque types: combined samplers (`sampler2D`, `isampler3D`,
  `sampler2DShadow`, ...), textures (`texture2D`, `utextureCube`, ...),
  `sampler`, `samplerShadow`, images (`image2D`, `uimageBuffer`, ...),
  subpass inputs (`subpassInput`, `subpassInputMS` and i/u forms), for all
  dimensions (1D, 2D, 3D, Cube, Rect, Buffer, arrays, MS).
- Structs, arrays (also of opaque types), arrays of arrays. Opaque struct
  members are not supported (see Semantic analysis).
- Implicit conversions of section 4.1.10 (int to uint, int/uint to float,
  int/uint/float to double). An int or uint operand of a matrix operator
  converts to float or double (`m * 2`, `m += 1`, `m * ivec2(1)`); there are
  no int matrices.
- Not in Vulkan GLSL: `atomic_uint`, default-block uniforms that are not
  opaque (plain `uniform float x;`), subroutines.

## Built-ins (`front/builtins`)

- All built-in functions of GLSL 4.50 section 8 that are valid for the
  vertex, fragment and compute stages, with all overloads (angle,
  exponential, common, floating point, geometric, matrix, vector relational,
  integer, texture incl. gather, offsets, projection, gradients and queries,
  image incl. atomics, atomic memory, derivative, interpolation, shader
  invocation control, memory barriers, packing). The Vulkan sampler
  constructor form `sampler2D(texture2D, sampler)` and `subpassLoad`.
- All built-in variables and constants of section 7 for the three stages,
  with the Vulkan names (`gl_VertexIndex`, `gl_InstanceIndex`; not
  `gl_VertexID`, `gl_InstanceID`).
- The table in `front/builtins` lists each function with its signatures and
  the stages where it is valid.

## Semantic analysis (`front/sema`)

`sema_run` runs once per stage on the parsed AST of one program
(`@vs`, `@fs` or `@cs` snippet). It annotates the AST for `spirv/lower`:

- Each expression gets its type (`ty`). Identifiers get their symbol
  (`sym`), calls to built-ins their signature (`bsig`), field access the
  member index or the swizzle components.
- Implicit conversions become explicit `AST_CONVERT` nodes.
- Initializer lists become constructors (`AST_CTOR`) of the declared type.
- Constant expressions get their folded value (`cval`) and a constness:
  `FULL` (compile-time constant) or `SPEC` (depends on a specialization
  constant).

The symbol table (`sema.globals`) holds all global variables, blocks and
used built-in variables with their storage, layout values (`layout`:
`location`, `binding`, `set`) and, for blocks, the member offsets. Function
symbols keep their parameters, definition and calls in `fn`. The context
also holds the stage settings (execution modes, `sema.modes`): `local_size`
and `local_size_*_id`, `early_fragment_tests` and the `gl_FragDepth` depth
layout.
`--x-stop-after sema` prints the symbol table and the typed AST.

Name lookup: the context keeps a stack of declared names (one entry per
declaration, a scope is a start index in it) and a `base/map` from a name
to its newest entry. Each entry has the index of the older entry with the
same name (the one it shadows). A lookup is one map probe; the current
scope check compares the entry with the scope start; the end of a scope
sets the map back to the older entries. The overloads of a user function
come from the chain of the name, only global entries, in declaration
order. Each function symbol has its index in `sema.funcs` (`fn.index`)
for the recursion check and the call graph walk of `spirv/lower`. So
long programs (many functions, long call chains) do not take quadratic
time. The call graph walks use an explicit stack in arena memory, not C
recursion, so a long call chain does not overflow the C stack.

Rules:

- Expressions follow sections 5 and 6 of the GLSL spec: operand
  types, implicit conversions, l-values (no writes to `const`, inputs,
  uniforms, `readonly`, or swizzles with repeated components), constructors
  (component counts, matrix from matrix, arrays, structs, Vulkan sampler
  constructors).
- Overload resolution follows section 6.1: an exact match wins, else the
  single best match by conversion rank, else the error "ambiguous call". A
  built-in that exists only in another stage gives the error
  "'f(...)' is not available in <stage> shaders". A function name can have
  any number of overloads.
- Built-in argument rules: texture offsets and gather components are
  constant expressions, atomic functions take a buffer or shared variable,
  `interpolateAt*` takes a fragment shader input.
- Memory qualifiers (glslang rules and wording): `imageLoad` and the image
  atomics on a `writeonly` image are an error ("'imageLoad': can't read
  from writeonly image 'img'"), `imageStore` and the image atomics on a
  `readonly` image too ("can't write to readonly image"). A read of a
  `writeonly` buffer variable or member is an error ("can't read from
  writeonly variable 'd'", "... member 'a'"); reads are all uses except the
  left side of `=`, an `out` argument and the base of `.length()`
  (compound assignments, `++`/`--` and `inout` arguments read). This is
  stricter than glslang, which accepts compound assignments, `++`/`--` and
  `inout` arguments on `writeonly` buffer memory (a decision, keep it).
- Constant folding covers literals, operators (not the comma operator),
  constructors, swizzles, indexing, and the component-wise built-ins
  (`min`, `max`, `clamp`, `abs`, `sqrt`, `dot`, `cross`, `length`,
  `normalize`, ...). Other built-ins with constant arguments give a constant
  without a value. Integer division by zero folds like glslang (int:
  `0x7FFFFFFF`, uint: `0xFFFFFFFF`, `x % 0` is `x`).
- Float to integer in constant folding (constructors, conversions, constant
  array sizes): truncate toward zero, NaN gives 0, values out of range
  saturate (int: `int(1e30)` is `2147483647`, `int(-1e30)` is
  `-2147483648`; uint: `uint(1e30)` is `4294967295u`). A negative value to
  uint goes through int (as glslang on x86): `uint(-1.0)` is `4294967295u`,
  `uint(-1e30)` is `2147483648u`. The result is the same on all hosts (the
  rule of D3D and WGSL; C casts are undefined here). `types_f2i()` is the
  one helper for it. Integer built-ins wrap around like GPUs:
  `abs(-2147483647 - 1)` is `-2147483648`. The optimizer does not fold such
  conversions (`05-optimizer.md`).
- Specialization constants fold with their default values (array sizes,
  `gl_WorkGroupSize`). Where the spec requires a compile-time constant
  (case labels), a spec-constant expression is an error. A `const` global
  can have a spec-constant initializer (`const int M = N*2;`, `N` a
  specialization constant), as in glslang: `M` is a spec-constant
  expression too, not a compile-time constant. A spec-constant index is
  checked against the array or vector size with its default value (error
  "index N is out of range (size M)"). glslang does not check it, but
  sokol_gfx has no specialization, so the default is the value, and the
  GLSL output (the spec constant is its default value there) would not
  compile.
- Declarations: scopes of section 4.2 (the function body shares the
  parameter scope; a loop body has no extra scope), storage and qualifier
  rules per stage, stage in/out type rules (`flat` for integer fragment
  shader inputs, no bool in/out, ...), implicitly sized arrays (the size
  comes from the largest constant index or a later redeclaration),
  redeclaration of built-ins (`gl_PerVertex`, `gl_ClipDistance`,
  `gl_FragDepth` with a depth layout, `invariant gl_Position`; a
  redeclaration has no initializer, else "invalid redeclaration of
  built-in 'x'"). `invariant` is allowed on vertex and fragment shader
  outputs (as glslang), not on vertex shader inputs.
- Precision qualifiers (`highp`, `mediump`, `lowp`) only on float, int,
  uint and opaque types (also vectors, matrices and arrays of them), as
  glslang: on `bool`, `double` and struct types the error is "type 'T'
  can't have a precision qualifier". Else they have no effect.
- Blocks: std140 for uniform blocks, std430 for buffer and push_constant
  blocks, `row_major`/`column_major`, `offset` and `align` with alignment
  and overlap checks, runtime arrays only as the last buffer member, one
  push_constant block.
- Layout qualifiers are checked per context (variable kind, stage,
  in/out). Image formats must match the image type. Values are
  non-negative and at most the glslang limits: `location` 4094,
  `component` 3, `index` 254, `binding` 65534, `set` 62,
  `input_attachment_index` 254, `constant_id` and `local_size_*_id` 2046,
  `xfb_buffer` 14, `xfb_offset` 8190, `xfb_stride` 16382, `offset` and
  `align` 268435456 (the block size limit), `local_size_*` 2147483647
  (then the range check 1..1024, 1..64). Error "value of layout qualifier
  'x' is too large (max N)". `component` and `index` need a `location` in
  the same layout (as glslang, error "layout qualifier 'component' needs
  'location'").
- Size limits (`front/sema`, so that sizes and offsets fit in `int`):
  - An array size is at most 4194304 (`SEMA_MAX_ARRAY_SIZE`, error
    "array size N is too large (max 4194304)"). A type (arrays and structs
    included, an opaque element counts as one) has at most 4194304
    scalars (errors "array of 'T' with size N is too large (more than
    4194304 scalars)", "type 'S' is too large (...)"). A constant index
    into an implicitly sized array is at most 4194303.
  - A block member ends at most at byte 268435456
    (`SEMA_MAX_BLOCK_SIZE`, error "block 'B' is too large (more than
    268435456 bytes)").
  - Arrays and structs nest at most 64 levels in a type
    (`SEMA_MAX_TYPE_DEPTH`, error "type nesting too deep (more than 64
    levels of arrays and structs)").
  - A struct with an error is declared without a type: its uses give no
    more errors.
- Arrays of `void` are an error ("array elements can't be void").
- Statements: conditions are `bool`, `break`/`continue` placement, switch
  rules (int or uint selector, unique constant labels with a folded value,
  so a built-in that is not folded such as `floatBitsToInt(1.0)` is an
  error like in glslang, no statement before the first label), `return`
  types, `discard` only in fragment shaders.
- Opaque arguments of user functions: a sampler constructor
  (`sampler2D(t, s)`) must appear at its point of use, not as an argument
  of a user function. An image (or array of images) with a format
  qualifier can't be an argument (parameters have no format, so the SPIR-V
  types would differ; glslang makes invalid SPIR-V here). Memory
  qualifiers are allowed on image and image array parameters.
- Calls in global initializers count as calls from `main` (the
  initializers run at the start of `main`).
- Final checks: `void main()` exists, called functions are defined, no
  recursion, implicitly sized arrays have a size. The recursion check is
  a depth-first search from each function in declaration order (calls
  in order). The first call of a function that is on the search stack
  is the error, at the declaration of that function; the check stops
  there (one error).

Not checked in `front/sema`:

- In/out locations: they are optional; `spirv/lower` assigns the missing
  ones (like the glslang auto-location mapping of sokol-shdc, see
  `04-spirv-ir.md`).
- Bindings: they are optional here; the sokol rules check them on the
  reflection data.

Limitations:

- Opaque types as struct members are not supported (error
  "opaque types in structs are not supported").
- `texelFetch` and other functions on a `texture*` without a sampler (a
  glslang extension behaviour) are not supported. The GLSL 4.50 spec does
  not allow them either.
- A write through a dynamic index into a swizzle (`v.zw[i] = 1.0`,
  `v.zw[i]++`, `v.zw[i] += x`, `v.zw[i]` as an `out` or `inout` argument)
  is not supported (error "this assignment target is not supported" in
  `spirv/lower`). glslang accepts it. A constant index (`v.zw[1] = 1.0`)
  and a read (`x = v.zw[i]`) are supported.
- GLSL 4.60 built-ins and the noise functions are not in the built-in
  table.
- `gl_Max*` constants take the glslang default resource values.

## sokol-shdc rules (checked on reflection data)

- Uniform blocks: `layout(binding=N) uniform name { ... };` N in 0..7.
  Member types: float, vec2-4, int, ivec2-4, mat4, arrays of vec4, ivec4, mat4.
  An instance name is allowed. std140 layout.
- Vertex inputs: scalars and vectors only. A matrix or array vertex input
  is an error ("vertex input 'm': arrays and matrices are not supported as
  vertex attributes"): sokol_gfx has one vertex attribute per location and
  the reflection one per variable. sokol-shdc accepts a single matrix, but
  its reflection then misses the attributes of the other columns.
- Storage buffers: `layout(binding=N) [readonly] buffer name { T items[]; };`
  N in 0..31, one flexible array member, struct or basic element type,
  std430 layout. Read-only in vertex and fragment shaders.
- Textures and storage images: `layout(binding=N)`, N in 0..31.
  Storage images only in compute shaders, `writeonly` or no qualifier, and
  the shader must write each storage image (sokol_gfx has no readonly
  storage images: use a texture).
- Samplers: `layout(binding=N)`, N in 0..13.
- Textures, storage buffers and storage images share one binding space (views).
- Combined image samplers as uniform variables are not allowed. Use
  separate textures and samplers.
- Bindings in a program are unique per resource class across all stages,
  and a binding used in two stages must have the same declaration.
