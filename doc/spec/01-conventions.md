# Conventions

LLM maintained.

## Layout

- `src/skcc.h`: the compiler as a single-file C library in
  sokol/stb style. The public API is at the top, the implementation follows
  under `#ifdef SKCC_IMPL` (see `12-api.md`).
- The implementation has sections per module. A section starts with a
  marker comment: `// >>> <group>/<module>.h` (types, macros and constants
  that other modules use) or `// >>> <group>/<module>.c` (code, and the
  types that only the module uses). All `.h` sections come first, then the
  `.c` sections in dependency order, `job.c` (the pipeline) and `api.c` (the
  public functions) last. `job.h` and `api.h` have the pipeline types and
  the global state `_skcc`. A module without shared types has no `.h`
  section, its description is at the top of the `.c` section. Find a
  section with `grep -n '^// >>> ' src/skcc.h`.
- Module groups, in dependency order (a module uses only its own group and
  groups to its left): `base`, `front`, `spirv`, `opt`, `back`, then `job`
  and `api`.
- No prototypes: a function is defined before its first use. Order the
  modules and the functions in a module so. Only recursion needs a forward
  declaration, with the comment `// forward declaration (recursion)` just
  before the first use.
- The specs name modules by their section (`spirv/reflect` is the section
  `// >>> spirv/reflect.c`), and private names without the prefix
  (`refl_stage()` is `_skcc_refl_stage()`, `STAGE_VS` is `_SKCC_STAGE_VS`).
- `src/`: the command line tool, one `.h`/`.c` pair per module, one directory
  level: `driver/cli`, `driver/driver`, `driver/fs`, `driver/bytecode`,
  `out/out`, `out/common`, `out/clang`, `out/zig`, `out/bare`, `out/yaml`.
  `src/app/main.c` has `main()`, `src/app/unity.h` includes the `skcc.h`
  implementation and the tool's `.c` files.
- The tool uses private parts of `skcc.h` (they are `static`), so it is a
  unity build: one translation unit, `src/app/main.c`. The tool's `.c` files
  are included by `src/app/unity.h`, not compiled on their own.
  `driver/bytecode.c` is included last (it includes `windows.h`).
- Includes in `src/` use the group path: `#include "out/out.h"`. The include
  roots are the repository root and `src/`.
- Tests: `tests/<group>_<module>_test.c`, one file per module (or `skcc.h`
  section), `tests/skcc_api_test.c` for the public API, plus `tests/main.c`
  (the unity build of the tests), `tests/test.h`, `tests/pipe.{h,c}`.

## Build

- fibs meta-build system: `./fibs config`, `./fibs build`, `./fibs run skcc-test`.
- Targets: `skcc` (command line tool, `src/app/main.c`) and `skcc-test`
  (tests, `tests/main.c`). Both are single translation units.
- fibs files: `fibs.ts` (local development: `skcc` and `skcc-test`),
  `fibs-skcc-lib.ts` (for other projects: the interface target `skcc-lib`)
  and `fibs-skcc-tool.ts` (for other projects: the command
  `fibs skcc install` and the job `sokolskcc`; the target `skcc` exists
  only during the install; its compiler options are shared with
  `fibs.ts`). Both import modules can be imported into one project.
- `build_macos.sh`, `build_linux.sh`, `build_win.cmd`: build the tool into
  `build/` with the C compiler only (no cmake, no fibs; `build_win.cmd`
  runs in a Visual Studio Developer Command Prompt). CI runs them.
- Warnings: `-Wall -Wextra -Wpedantic -Wshadow`, errors in debug mode. `/W4` on MSVC.
  `SKCC_ASSERT_UNREACHABLE()` is noreturn: write no statement after it
  except `break` (MSVC warning C4702). Clang gets `-Wunreachable-code-return`
  for a `return` after it; clang does not report other dead statements
  that use macros (e.g. `ok = false;`).
- `skcc.h` alone must compile without warnings with
  `-Wall -Wextra -Wpedantic -Wshadow` (also without `-Wno-unused-parameter`).

## skcc.h rules

- No dependencies except the C standard library.
- No I/O: the only `stdio.h` function is `vsnprintf()` (`_skcc_snprintf()`
  is the `snprintf()` replacement). Ask before using another I/O function.
  Files come from the include callback, messages go to the result and the
  logger.
- Outside `skcc.h` (command line tool only): file access, calls of the
  external compilers (`--bytecode`, `driver/bytecode`), the output writers
  (`out/*`: C header, Zig, bare, YAML).
- Public names: `skcc_` (functions, types), `SKCC_` (macros, enum values).
  Public structs follow the sokol style: designated init, zero means default.
- Private names: `_skcc_` and `_SKCC_`. Names of a module's exported
  functions and types keep the module name: `_skcc_arena_alloc()`,
  `_skcc_lex_run()`, `_SKCC_TOK_IDENT`. Module-local names add the module:
  `_skcc_glsl_atomic_name()` (local `atomic_name()` in `back/glsl`).
- Private functions are `_SKCC_PRIVATE` (`static`, and unused on GCC/clang).
  Private data is `static`.
- `SKCC_ASSERT()` can be overridden by the user.
- License: zlib/libpng (`LICENSE`). The top comment of `skcc.h` ends with
  the license text, keep both in step.

## C style

- C99. Compatible with MSVC C11 mode. No VLAs, no compiler extensions.
  The `skcc.h` implementation is C, not C++ (the declarations work in C++).
- 4-space indent, braces on the same line, always braces.
- Names: `snake_case`. Types end in `_t`. Enum values are `UPPER_CASE`.
  In `src/`, public names start with the module prefix: `out_clang()`,
  `cli_parse()`.
- Prefix `_` is only used for the private names of `skcc.h`.
- Every `switch` case ends with `break;` or `return`, also the last case.
- `skcc.h` implementation and the tool in `src/`: modern C99 as in sokol-samples.
  - Struct values with designated initializers: `T x = { .a = 1, .b = b };`,
    `*p = (T){ .a = 1 };`, `f(&(T){ .a = 1 })`, zero: `T x = {0};`. No
    `memset()` followed by single field assignments. Zero memory only for
    arrays and for memory whose bytes are compared (`memcmp()`). `skcc.h`
    calls `_skcc_clear(ptr, size)` for it, not `memset()`.
  - Results are return values, also structs, not out parameters. A result
    that can fail is a struct with the value and `bool ok`, or uses an
    invalid value (`-1`, `NULL`, empty string). Pointer parameters are for
    objects that the function changes (context, arena, string builder,
    array to append to) and for large inputs.
  - Large structs get internal structure: related fields in named nested
    structs (for example the inputs and the results of the job).
- No two calls with side effects in one expression (argument evaluation
  order is unspecified). Side effects: new ids, instructions, output text,
  diagnostics, changes of a context; arena allocation alone does not count.
  Put such calls in separate statements, in the order the work must happen.
  This also applies to initializer lists and to `_SKCC_LOWER_OPS()`.
- Comments: short, Simplified Technical English.
- Every file starts with the line `// LLM maintained`.

## Memory

- Arena allocation (`base/arena`). A compile job owns one arena. Everything
  is freed at once when the job ends.
- The arena chunks come from `skcc_desc_t.allocator` (default `malloc()` and
  `free()`).
- No `free()` of single objects. No reference counting.
- One allocation is at most `SIZE_MAX / 4` bytes (`SKCC_ASSERT()`). Sizes
  from user input are limited before (input texts: 256 MB, see
  `02-input-format.md`), so string lengths and counts fit in `int`.
- Growable arrays: `base/arr` macros on arena memory.
- Hash map: `base/map`, from byte keys (`map_get_str()`/`map_set_str()`
  for strings, `map_get_words()`/`map_set_words()` for word arrays) to
  `int` values. Open addressing with linear probing in arena memory, the
  number of slots is a power of 2 and at most half of them are used (else
  the map grows to twice the size by rehash). Insert copies the key into
  the arena. There is no delete: set the value -1, `map_get()` also
  returns -1 for a missing key. The hash is FNV-1a over the key bytes (no
  pointer values). Never iterate over the slots for output (see
  Determinism). Use it for lookups that would scan a list that grows with
  the input (`front/sema` names, unique SPIR-V types and constants,
  the used names and member names of `back/textgen`).
- Strings: `str_t` (pointer + length), not null-terminated by default.
  `str_cstr()` makes a null-terminated copy in the arena.

## Errors

- User errors (bad input) go through `base/diag`: message with file, line,
  column, severity. The compile continues to the end of the current phase
  when it is safe, then stops when there are errors.
- Internal errors (bugs) use `SKCC_ASSERT()`. In debug and release builds
  an internal error logs the location (log level 0, panic) and calls
  `abort()`.
- Out of memory is fatal: log and `abort()`. The command line tool's
  allocator prints a message and exits with code 20 before that.
- No `setjmp`/`longjmp`.

## Determinism

- The output depends only on the input files and the command line.
- No hash-map iteration order in the output. No pointers in the output.
- No time stamps in the output.
