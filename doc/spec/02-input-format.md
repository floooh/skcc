# Input format

LLM maintained.

Same as sokol-shdc: GLSL 450 with `@tag` lines. Reference:
`sokol-tools/docs/sokol-shdc.md` and `sokol-tools/src/shdc/input.cc`.
The module is `front/input`.

## Reading lines

1. Read the root file. Files come from a read callback: the command line
   tool reads the file system, `skcc_compile()` gives `source` for the root
   path and calls the include callback for the other files (`12-api.md`).
   Lines end at `\n`. Remove a `\r` before `\n`.
2. Remove comments (`//...` and `/*...*/`) before tag detection. Block
   comments that span lines leave empty lines, so line numbers stay valid.
   A comment inside a string is not possible in GLSL, so no string handling.
3. `@include path` (inside or outside a code block): insert the lines of the
   file in place of the tag line. The path is relative to the directory of
   the root file. No whitespace or quotes in the path. Includes can nest
   (at most 32 levels). As in sokol-shdc, a file can be loaded only once:
   a second `@include` of a loaded file (a cycle, or the same file
   included twice) is the error "Detected @include file cycle: 'path'".
4. Every line keeps its origin: file index and 1-based line number.
   Diagnostics always use the origin.
5. Size limit: 256 MB (`_SKCC_MAX_TEXT_LEN`, 2^28 bytes) for each file
   ("file 'path' is too large (max 268435456 bytes)", also from the
   command line tool's file reader and for `skcc_compile_desc_t.source`)
   and for all files together ("input is too large with 'path' (max
   268435456 bytes in all files)"). The code of a block with its
   `@include_block` code has the same limit (see the rules below). Sizes
   and line numbers so stay far from `INT_MAX`.

## Tag detection

- A line is a tag line when its first whitespace-separated token starts
  with `@`.
- `#pragma sokol @tag args` is the same as `@tag args`. Whitespace between
  `#` and `pragma` is allowed. `#pragma sokol` without `@tag` is an error.
  Other `#pragma` lines are normal GLSL lines.
- An unknown tag is an error: `unknown meta tag: @xyz`.
- A tag line has at most 64 words (with `#pragma sokol`). More words are
  the error "@tag tag has too many args (max 64 words in a tag line).".

## Tags

| Tag | Args | Where | Effect |
|-----|------|-------|--------|
| `@module` | name | outside blocks, once | prefix for generated names |
| `@ctype` | glsl_type c_type | outside blocks | C type for uniform members; glsl_type as accepted by sokol-shdc (float, vecN, bool, bvecN, int, ivecN, uint, uvecN, matN, matNxM, int64_t, uint64_t); no duplicates |
| `@header` | text... | outside blocks | text line copied to the output header, in order; the words joined with single spaces (as sokol-shdc) |
| `@block` | name | outside blocks | start a code block |
| `@vs` | name | outside blocks | start a vertex shader |
| `@fs` | name | outside blocks | start a fragment shader |
| `@cs` | name | outside blocks | start a compute shader |
| `@end` | - | inside a block | end the current block |
| `@include_block` | name | inside a block | insert the lines of a previous `@block`, `@vs`, `@fs` or `@cs` |
| `@include` | path | anywhere | insert a file (see above) |
| `@program` | name vs fs, or name cs | outside blocks | define a program |
| `@glsl_options`, `@hlsl_options`, `@msl_options` | `fixup_clipspace`, `flip_vert_y` (1 or more) | inside `@vs` | backend options for this shader |
| `@image_sample_type` | texture type | anywhere | type: float, unfilterable_float, sint, uint, depth; texture name unique |
| `@sampler_type` | sampler type | anywhere | type: filtering, nonfiltering, comparison; sampler name unique |
| `@const` | type name value | outside blocks | type: int, uint, bool; see below |

Rules:

- Names of `@block`, `@vs`, `@fs`, `@cs` share one name space and are unique.
- `@include_block` can reference any snippet (`@block`, `@vs`, `@fs`,
  `@cs`) that is closed already (as sokol-shdc), not the open snippet
  itself. Else the error is "@block 'name' not found for including.".
  A block can include a block more than once, so the code can double per
  level: when the code of the current block gets larger than 256 MB, it is
  the error "@include_block 'name': code is too large (max 268435456
  bytes)".
- `@program` must reference existing shaders of the correct stage. Program
  names are unique. At least one `@program` must exist.
- The file must not end inside a block: `final @end missing.`
- Lines outside blocks that are not tags are ignored.
- Error messages for tags use the same text as sokol-shdc (see `input.cc`),
  so that existing tooling and users see the same errors.

## @const

- `int`: decimal or `0x` hex, 32-bit signed range. A `-` only on a decimal
  value (`-0x10` is an error). Else the error "value of int @const 'X'
  must be a valid signed 32-bit integer (got '...')".
- `uint`: decimal or `0x` hex, 32-bit unsigned range, no sign. GLSL value
  gets a `u` suffix. Else the error "... must be a valid unsigned 32-bit
  integer ...".
- As sokol-shdc (`std::from_chars`): no `+`, any number of leading zeros.
- `bool`: `true` or `false`.
- The name is a valid identifier, unique, and does not start with `gl_`.
- Each const becomes a line `const <type> <name> = <value>;` at the start of
  every shader source (after the defines, see below). The output header
  also gets the const (see `08-output-formats.md`).

## Shader source assembly

For each `@vs`, `@fs`, `@cs` and each target language family, the input
module makes one source text. The source has these lines, in order:

1. `#define SOKOL_GLSL (1)` or `SOKOL_HLSL`, `SOKOL_MSL`, `SOKOL_WGSL`.
   The spirv_vk target uses no family define (same as sokol-shdc).
2. `#define <name> (1)` for each `--defines` name.
3. The `@const` lines.
4. The block lines (with `@include_block` expanded).

skcc does not insert `#version 450`. The front end is always GLSL 450.
The define lines (1. and 2.) get a synthetic origin (`<skcc>`, line 1, 2,
...). Each `@const` line (3.) gets the location of its `@const` tag. The
line map maps every other line to its file and line.

## Diagnostics

Format, selected with `-e`/`--errfmt`:

- gcc (default): `<file>:<line>:<col>: error: <message>`
- msvc: `<file>(<line>): error: <message>`

Warnings use `warning` in place of `error`. Column is 1-based. When the
column is unknown, gcc format uses column 0.
