# Conventions

LLM maintained.

## Layout

- `src/<group>/<module>.h` and `src/<group>/<module>.c`: one pair per module.
- Exactly one directory level under `src/`. No deeper directories.
- Groups, in dependency order (a module uses only its own group and groups to
  its left): `base`, `front`, `spirv`, `opt`, `back`, `out`, `driver`, `app`.
- `src/app/main.c` is the only file without a header. It only calls `driver/cli` and `driver/driver`.
- Includes use the group path: `#include "base/arena.h"`. The include root is `src/`.
- Tests: `tests/<group>_<module>_test.c`, one file per module, plus `tests/main.c`
  and `tests/test.h`.

## Build

- fibs meta-build system: `./fibs config`, `./fibs build`, `./fibs run skcc-test`.
- Targets: `skcc-lib` (all modules), `skcc` (CLI), `skcc-test` (tests).
- `fibs.ts` finds the source files in each group directory. A new file
  needs `./fibs config` to be picked up (`./fibs build` alone does not).
- Warnings: `-Wall -Wextra -Wpedantic -Wshadow`, errors in debug mode. `/W4` on MSVC.
  `SKCC_ASSERT_UNREACHABLE()` is noreturn: write no statement after it
  except `break` (MSVC warning C4702). Clang gets `-Wunreachable-code-return`
  for a `return` after it; clang does not report other dead statements
  that use macros (e.g. `ok = false;`).

## C style

- C99. Compatible with MSVC C11 mode. No VLAs, no compiler extensions.
- 4-space indent, braces on the same line, always braces.
- Names: `snake_case`. Public names start with the module prefix:
  `arena_alloc()`, `str_eq()`, `lex_next()`. Types end in `_t`.
  Enum values are `UPPER_CASE` with the module prefix: `TOK_IDENT`.
- Private functions and data are `static`. Prefix `_` is not used.
- Every `switch` case ends with `break;` or `return`, also the last case.
- Comments: short, Simplified Technical English.
- Every file starts with the line `// LLM maintained`.

## Memory

- Arena allocation (`base/arena`). A compile job owns one arena. Everything
  is freed at once when the job ends.
- No `free()` of single objects. No reference counting.
- Growable arrays: `base/arr` macros on arena memory.
- Strings: `str_t` (pointer + length), not null-terminated by default.
  `str_cstr()` makes a null-terminated copy in the arena.

## Errors

- User errors (bad input) go through `base/diag`: message with file, line,
  column, severity. The compile continues to the end of the current phase
  when it is safe, then stops when there are errors.
- Internal errors (bugs) use `SKCC_ASSERT()`. In debug and release builds
  an internal error prints the location and calls `abort()`.
- Out of memory is fatal: print a message and `exit(10)`.
- No `setjmp`/`longjmp`.

## Determinism

- The output depends only on the input files and the command line.
- No hash-map iteration order in the output. No pointers in the output.
- No time stamps in the output.
