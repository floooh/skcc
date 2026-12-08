# Testing

LLM maintained.

## Unit tests (`skcc-test`)

- Own minimal test framework in `tests/test.h` (no dependency):
  `TEST(name)`, `T_ASSERT(cond)`, `T_EQ_INT(a, b)`, `T_EQ_STR(a, b)`.
  Tests register through a list in `tests/main.c`.
- One test file per module: `tests/<group>_<module>_test.c`.
- `./fibs run skcc-test [filter]` runs all tests, or tests whose name
  contains `filter`.
- Each new feature and each bug fix gets a test.

## Front end tests

- Small inline sources in the test files (C string literals).
- Expected: token lists, AST dumps, SPIR-V text dumps (`spv_dump`), diagnostics.
- Language coverage tests: one test per grammar rule, type, qualifier and
  built-in function group of `03-glsl-language.md`, independent of the corpus.

## Corpus scripts (from milestone 1)

- `tests/corpus.sh [phase]` runs skcc up to `phase` (default `parse`) over
  `sokol-samples/sapp/*.glsl`, `sokol-tools/test/*.glsl` and
  `sokol-tools/test/sapp/*.glsl`. Files with an expected error are listed
  in the script with the reason.
- `tests/glslang_corpus.sh [phase]` runs skcc over the glslang test shaders
  (`.vert`, `.frag`, `.comp` with `#version 430`..`460`, no glslang error,
  only core 4.50 extensions). Expected failures are listed in the script.
- Both scripts must report `fail=0` before a front end milestone is done.

## Corpus tests (milestone 7)

- Corpus: `sokol-samples/sapp/*.glsl` and `sokol-tools/test/*.glsl`
  (path from the environment variable `SKCC_CORPUS`; the test skips when unset).
- Every corpus file must compile for all targets without errors, except the
  sokol-tools test files that test an error on purpose (for example
  `bind_limits_exceeded_*.glsl`, `inout_mismatch.glsl`); these must give
  the same error as sokol-shdc.
- Golden reflection: compare the `sg_shader_desc` init lines (`desc.` lines)
  and the `#define`/struct lines of the skcc header with the sokol-shdc
  header. Shader source arrays are not compared.

## External oracles (optional, skipped when the tool is missing)

| Output | Tool |
|--------|------|
| SPIR-V | `spirv-val` |
| GLSL | `glslangValidator` |
| MSL | `xcrun -sdk macosx metal -c` |
| HLSL | `fxc.exe` (Windows) or `dxc -T vs_6_0` as a syntax check |
| WGSL | `naga` or `tint` |
| reflection | `sokol-shdc` (from `sokol-tools-bin`) |

The script `tests/oracle.sh` runs the oracles over the corpus output.

## Runtime test

The final check: build sokol-samples with skcc in place of sokol-shdc
(fibs-utils job option) and run the samples on each backend.
