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
- `#version`: error, because skcc sets the version (same as sokol-shdc,
  where glslang rejects a `#version` that is not first).
- `#line N` and `#line N S`: change the line number of the next line and
  the source string number (`__FILE__`). Diagnostics use the new line number.
- `#extension name : behavior` (`require`, `enable`, `warn`, `disable`;
  `all` only with `warn` or `disable`): extensions that are core in 4.50 are
  accepted without a message. An unknown extension with `require` is an
  error, with other behaviors a warning.
- Predefined macros: `__LINE__`, `__FILE__`, `__VERSION__` (450),
  `GL_core_profile` (1), `VULKAN` (100), and `<extension> 1` for each core
  4.50 extension in the list in `front/pp.c`.
- Macro names starting with `GL_` are reserved (error). `__` in a macro name
  is allowed (glslang only warns).
- `#if` expressions: integer arithmetic in 64 bits, as in the C preprocessor.

## Lexical rules (`front/lex`)

- All GLSL 4.50 tokens, literals with `u`/`U`, `f`/`F` and `lf`/`LF` suffixes,
  decimal, octal and hex integers, line continuation.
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
- Structs, arrays (also of opaque types), arrays of arrays.
- Implicit conversions of section 4.1.10 (int to uint, int/uint to float,
  int/uint/float to double).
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

## sokol-shdc rules (checked on reflection data)

- Uniform blocks: `layout(binding=N) uniform name { ... };` N in 0..7.
  Member types: float, vec2-4, int, ivec2-4, mat4, arrays of vec4, ivec4, mat4.
  An instance name is allowed. std140 layout.
- Storage buffers: `layout(binding=N) [readonly] buffer name { T items[]; };`
  N in 0..31, one flexible array member, struct or basic element type,
  std430 layout. Read-only in vertex and fragment shaders.
- Textures and storage images: `layout(binding=N)`, N in 0..31.
  Storage images only in compute shaders, `writeonly` or no qualifier.
- Samplers: `layout(binding=N)`, N in 0..13.
- Textures, storage buffers and storage images share one binding space (views).
- Combined image samplers as uniform variables are not allowed. Use
  separate textures and samplers.
- Bindings in a program are unique per resource class across all stages,
  and a binding used in two stages must have the same declaration.
