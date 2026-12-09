# Public API of skcc.h

LLM maintained.

`skcc.h` is a single-file C library in sokol/stb style. The declarations
are always visible; the implementation is compiled where `SKCC_IMPL` is
defined before the include. Section `api` of `skcc.h`, tests in
`tests/skcc_api_test.c`.

## Configuration defines

| Define | Meaning |
|--------|---------|
| `SKCC_IMPL` | compile the implementation in this translation unit |
| `SKCC_ENABLE_GLSL`, `SKCC_ENABLE_HLSL`, `SKCC_ENABLE_MSL`, `SKCC_ENABLE_WGSL`, `SKCC_ENABLE_SPIRV_VK` | backends that are compiled in; at least one, else `#error`. A shader language of a backend that is not enabled is the compile error `shader language '<slang>' is not enabled (SKCC_ENABLE_<X>)`. The command line tool and the tests enable all. |
| `SKCC_ASSERT(c)` | own assert macro; default: an always-on check that logs (panic) and calls `abort()` |
| `SKCC_SOKOL_GLUE` | add `skcc_shader_desc()`; `sokol_gfx.h` must be included before `skcc.h`, else `#error` |

## Functions

```c
void skcc_setup(const skcc_desc_t* desc);
void skcc_shutdown(void);
bool skcc_isvalid(void);
bool skcc_compile(const skcc_compile_desc_t* desc);
int skcc_num_messages(void);
skcc_message_t skcc_message(int index);
int skcc_num_programs(void);
const char* skcc_program_name(int index);
skcc_shader_t skcc_shader(const char* prog_name, skcc_slang_t slang);
const sg_shader_desc* skcc_shader_desc(const char* prog_name, sg_backend backend);  // SKCC_SOKOL_GLUE
```

- Global state, as the sokol headers. Not thread-safe.
- The output does not depend on the C locale of the host app: numbers in
  the source are read, and float literals are written, with `.` as the
  decimal separator also when `LC_NUMERIC` uses another one
  (`setlocale(LC_ALL, "de_DE.UTF-8")`). skcc.h finds the locale's separator
  with `vsnprintf()` and replaces it. Only a single-byte separator is
  supported (a multi-byte separator gives wrong numbers).
- `skcc_setup()`: allocator and logger (`skcc_desc_t`). Zero means
  default: `malloc()`/`free()`, no logging.
- `skcc_compile()`: discards the previous result, then compiles. Returns
  false when there are errors. The messages (errors and warnings, in the
  order of the command line tool) stay until the next compile. After 50
  errors, the other errors are dropped and a last error message says
  "too many errors (<n>), only the first 50 are listed". After a failed
  compile there are no programs.
- All strings and pointers of a result live in the compile arena: valid
  until the next `skcc_compile()` or `skcc_shutdown()`.
- `skcc_shader()`: the result of one program for one shader language
  (`skcc_slang_t`: `SKCC_SLANG_GLSL410` ... `SKCC_SLANG_SPIRV_VK`, one
  value, not a bit mask). `valid` is false when the program is not found,
  the language was not compiled or the value is out of range. Made on the first call and cached per
  program and language (later calls do not allocate). `skcc_program_name()`
  does not allocate.
- `skcc_shader_desc()`: the same data as an `sg_shader_desc`, made on the
  first call and cached per program and language. The shader language of
  a backend is the first compiled language that maps to it (as the
  sokol-shdc header: `glsl410` before `glsl430`, `glsl300es` before
  `glsl310es`, `hlsl4` before `hlsl5`). NULL when there is none.

## skcc_compile_desc_t

| Field | Meaning |
|-------|---------|
| `source` | annotated GLSL, null-terminated; NULL is an error ("no source"); at most 256 MB (error "file '<source_path>' is too large (max 268435456 bytes)", `02-input-format.md`) |
| `source_path` | path in messages and base directory of `@include`, default `"shader.glsl"` |
| `slangs` | `skcc_slangs_t`, one `bool` per shader language (`.slangs = { .metal_macos = true, .wgsl = true }`); all false is an error ("no target shader language") |
| `defines[SKCC_MAX_DEFINES]` | extra preprocessor defines (names, defined as `(1)`), as `--defines`; each name must be an identifier (`[A-Za-z_][A-Za-z0-9_]*`), else the error "invalid define name 'A=1' (must be an identifier)" (at most 64 characters shown, control characters as `\xNN`); the job checks it, so `--defines` too |
| `no_opt` | skip the optimizer, as `--x-no-opt` |
| `include.func`, `include.user_data` | `@include` callback |

The include callback gets the joined path (`source_path` directory and the
`@include` path, as `02-input-format.md`) and returns the null-terminated
file text or NULL (error "Failed to open @include file '<path>'", the
sokol-shdc text, at the `@include` line). skcc copies the text. A text
above 256 MB is an error, as for `source`. The
text must stay valid until `skcc_compile()` returns. skcc also copies
`source`.

## Results

`skcc_message_t`: `type` (error or warning), `path`, `line` and `column`
(1-based, 0: unknown), `text` (message without location). `path` is the
path of the source file or `@include` file of the message (as
`source_path` and the include callback get it). A message without a
source location has the path `<skcc>` and line 0: "no source", "no target
shader language", "shader language ... is not enabled", "too many
errors". Messages of the generated prefix lines also have the path
`<skcc>` (`02-input-format.md`).

`skcc_shader_t` has the layout of `sg_shader_desc` (sokol_gfx.h, views
version) with skcc types, plus `valid` and the resource names:

- `vertex_func`, `fragment_func`, `compute_func`: `source`
  (null-terminated, NULL for SPIR-V), `bytecode` (SPIR-V of `spirv_vk`),
  `entry` (`main`, or `main0` for MSL), `d3d11_target` (`vs_5_0` etc., HLSL only).
- `attrs[]`: index = location; `name` NULL when unused; `glsl_name` (GLSL),
  `hlsl_sem_name` `TEXCOORD` and `hlsl_sem_index` = location (HLSL).
- `uniform_blocks[]`: index = bind slot; `stage` NONE when unused; `name`,
  `size` (rounded up to 16), the backend bind slot of the language's family,
  `glsl_uniforms[]` (GLSL: a flattened block is one `FLOAT4`/`INT4` array
  named after the block, else one entry per member named
  `<instance>.<member>`). The layout is always std140.
- `views[]`: index = view bind slot; one of `texture`, `storage_buffer`,
  `storage_image` has a stage.
- `samplers[]`, `texture_sampler_pairs[]` (pairs: `glsl_name` for GLSL),
  `mtl_threads_per_threadgroup` (MSL compute), `label`
  (`<module>_<program>_shader`).

The values are the ones that the `-f sokol` header writes into its
`sg_shader_desc` (`08-output-formats.md`); the enums have the order of the
sokol_gfx enums. `skcc_pixel_format_t` has only the storage image access
formats.

## Logging

`skcc_logger_t.func` has the signature of `slog_func()` (sokol_log.h), tag
`"skcc"`:

| Level | Item | When |
|-------|------|------|
| 0 (panic) | `SKCC_LOGITEM_ASSERT_FAILED` | internal error, then `abort()` |
| 0 (panic) | `SKCC_LOGITEM_OUT_OF_MEMORY` | allocation failed, then `abort()` |

The logger gets only internal errors. The error and warning messages of
`skcc_compile()` are not logged, they are in `skcc_num_messages()` and
`skcc_message()`.

## Not in skcc.h

File access, the output formats (`08-output-formats.md`) and `--bytecode`
are in the command line tool. The tool uses the private pipeline
(`_skcc_job_t`: input, front end, reflection, backends, with
`--x-stop-after` dumps) directly.
