# Testing

LLM maintained.

## Unit tests (`skcc-test`)

- Own minimal test framework in `tests/test.h` (no dependency):
  `TEST(name)`, `T_ASSERT(cond)`, `T_EQ_INT(a, b)`, `T_EQ_STR(a, b)`.
  Tests register through a list in `tests/main.c`.
- One test file per module (`skcc.h` section or tool module):
  `tests/<group>_<module>_test.c`. `tests/skcc_api_test.c` tests the
  public API of `skcc.h` (`12-api.md`).
- Unity build: `tests/main.c` includes `src/app/unity.h` (the `skcc.h`
  implementation and the tool), `tests/pipe.c` and all test files, so the
  tests can call the private functions. File-scope names of a test file
  must be unique over all test files (prefix with the module name when
  needed); a test file `#undef`s its own macros at the end. The current
  pipe is the shared `tp` (`tests/pipe.c`), the scratch diagnostics the
  shared `diag` (`tests/test.h`).
- `SKCC_SOKOL_GLUE` tests: when `fibs.ts` finds `sokol_gfx.h` (env
  `SKCC_SOKOL_DIR`, default `~/projects/sokol`), `tests/main.c` includes it
  and the tests of `skcc_shader_desc()` run (only declarations of
  sokol_gfx.h are used, no sokol_gfx implementation). Without it they are
  skipped.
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
- From phase `lower` on, both scripts write the SPIR-V of each stage
  (`--save-intermediate-spirv`) and run `spirv-val --target-env vulkan1.0`
  on it. They must report `invalid-spirv=0`. glslang test shaders that are
  invalid for Vulkan on purpose (rectangle textures, arrays of arrays of
  blocks; glslang makes the same SPIR-V) are listed in `EXPECTED_INVALID`.
- Phases `glsl`, `hlsl`, `msl`, `wgsl` and `spirv` of `tests/corpus.sh`: write
  `-f bare` output for the targets of the language and check each file with
  the oracle: `glslangValidator -S vert|frag|comp` (GLSL),
  `glslangValidator -D -V -e main -S <stage>` (HLSL), `xcrun -sdk
  macosx metal -std=macos-metal1.2 -c` and `xcrun -sdk iphoneos metal
  -std=ios-metal2.0 -c` (MSL), `naga` when `.tools/bin/naga`
  exists, else Deno WebGPU (`deno run --unstable-webgpu --allow-read
  tests/wgsl_check.js <file>`, which compiles the module on a device with
  all adapter features) (WGSL), `spirv-val --target-env vulkan1.0`
  (SPIR-V). Errors "is not supported by <slang>" count
  as `unsupported`, not as failures. The script must report `fail=0` and
  `invalid-<phase>=0`. Files that test an error on purpose are listed in
  the script.
- `tests/pipe.c`: in-memory pipeline (input, front end, optimizer,
  reflection, backends through `back_gen()`) for the opt, reflect, back and
  out unit tests. `pipe_spirv_valid()` and `pipe_src_valid()` run spirv-val
  and the oracles of the phases above when they exist; `xcrun metal` also
  gets `-Wall -Werror=unused-variable -Werror=unused-const-variable` (no
  unused temporaries or constants in the MSL output). `p.no_opt` skips the
  optimizer. `T_SRC_HAS`/`T_SRC_HAS_NOT` check generated sources.
- `tests/glsl/*.glsl`: skcc coverage shaders (control flow, types, blocks,
  textures, images, built-ins, stage interfaces). `tests/corpus.sh` runs
  them first.
- `tests/build_tools.sh` builds `spirv-val`, `spirv-dis` and
  `glslangValidator` (with the HLSL front end) from the `sokol-tools/ext`
  sources into `.tools/bin` (not in git). The scripts and `tests/spirv_lower_test.c` use
  `.tools/bin/spirv-val` when it exists.

## Corpus tests (milestone 7)

- Corpus: `sokol-samples/sapp/*.glsl` and `sokol-tools/test/*.glsl`
  (path from the environment variable `SKCC_CORPUS`; the test skips when unset).
- Every corpus file must compile for all targets without errors, except the
  sokol-tools test files that test an error on purpose (for example
  `bind_limits_exceeded_*.glsl`, `inout_mismatch.glsl`); these must give
  the same error as sokol-shdc.
- Golden reflection: `tests/golden.sh [header|yaml|zig]` (needs sokol-shdc,
  `SOKOL_SHDC`). `header`: per slang, the header with `--reflection`
  without the comment block, shader arrays and source/bytecode lines.
  `yaml`: the `bare_yaml` reflection file and the list of written files,
  with and without `--reflection`. `zig`: `-f sokol_zig --reflection` with
  the slang sets of `yaml`, including the overview comment, without the
  shader comments, arrays and bytecode sizes. Known differences are counted apart:
  `inst` (GL instance names `_<id>` of anonymous uniform blocks: sokol-shdc
  uses the glslang SPIR-V id, skcc its own; each tool's GLSL uses its own
  name, so GL finds the uniforms) and `order` (same lines in another order:
  sokol-shdc orders resources by first use, skcc by declaration). Any other
  difference fails the script. Milestone 7 result: header same=950 inst=26
  order=75 diff=0, yaml same=359 order=8 diff=0. Milestone 8: zig same=238
  inst=18 order=19 diff=0. Errors only in skcc:
  `compute_int64.glsl` (spec 03); only in sokol-shdc: SPIRV-Cross limits
  (compute in glsl300es, sample mask in hlsl4, Tint errors in WGSL).

## External oracles (optional, skipped when the tool is missing)

| Output | Tool |
|--------|------|
| SPIR-V | `spirv-val` |
| GLSL | `glslangValidator` |
| MSL | `xcrun -sdk macosx metal -std=macos-metal1.2 -c` (iOS: `-std=ios-metal2.0`) |
| HLSL | `fxc.exe` (Windows) or `dxc -T vs_6_0` as a syntax check |
| WGSL | `naga`, or Deno WebGPU (`tests/wgsl_check.js`) |
| reflection | `sokol-shdc` (from `sokol-tools-bin`) |

The script `tests/oracle.sh` runs the oracles over the corpus output.

## Runtime comparison (manual, from milestone 5)

Build sokol-samples programs (GL, glsl410) in a scratch directory twice,
with the skcc header and with the sokol-shdc header. A forced include
replaces `sg_commit` and `sapp_frame_duration` (fixed 1/60 s), dumps the
framebuffer at frame 20, and a small tool compares the dumps. The sample
sources are not changed. Milestone 5 result: 22 samples equal (max delta 1),
sdf-sapp differs in 3 edge pixels (float order in a raymarcher): each
pixel is next to a large jump in the reference image, the generated code
is equal by inspection, and with `--x-no-opt` the image is equal.

MSL (milestone 6): a small Metal runner (scratch) compiles a compute kernel
(`main0`), binds one buffer at all buffer slots, dispatches it and dumps the
buffer. Compute shaders that write the results of the GLSL functions with
an own MSL form (findMSB, bitfield functions, packing, mod, outerProduct),
packed `vec3` layouts, array and struct copies, shared memory and atomics
(also atomicCompSwap) give equal buffers (bit for bit) with skcc and
sokol-shdc output.

WGSL (milestone 6): a Deno WebGPU runner (scratch) runs the same compute
shaders (storage buffer at `@group(1) @binding(0)`). sokol-shdc (Tint)
fails on both test shaders ("cannot take the address of a vector
component", `atomicStore` on an `f32`), so the reference is the skcc MSL
buffer.
Result: all integer, packing, atomic and layout words are equal; only
`radians`/`degrees` results differ by 1 to 2 ULP (WGSL built-ins against
MSL multiplies, within the WGSL precision rules).

## Runtime test

The final check: build sokol-samples with skcc in place of sokol-shdc
(fibs-utils job option) and run the samples on each backend.

## Zig build check (milestone 8, manual)

A scratch copy of sokol-zig (`~/scratch/skcc-zig`) has its `shdc`
dependency replaced by a local path whose `sokol-shdc` is a wrapper that
runs skcc. `zig build examples` (Zig 0.18-dev) builds the 13 shader
examples; an extra example references every declaration of every
generated module, so the reflection functions are compiled too. The
examples run without sokol_gfx validation errors on Metal.

## Static analysis

`tests/analyze.sh` runs the clang static analyzer (`clang --analyze`, the
Homebrew llvm clang when it exists) over the translation units
`src/app/main.c`, `tests/main.c` and `skcc.h` alone (with `SKCC_SOKOL_GLUE`
when a `sokol_gfx.h` is found). It prints the warnings and exits with 1
when there are any. It also exits with 1 when a clang run fails (a crash
or a broken toolchain), so that no output does not count as 0 warnings.
The result must be 0 warnings. `_skcc_assert_failed()`
is noreturn (GCC, clang and MSVC), so the analyzer does not follow paths
past a failed assert. A false positive gets an `SKCC_ASSERT()` for the
invariant.

## Backend configs

`tests/configs.sh` builds `skcc.h` with each backend alone
(`SKCC_ENABLE_GLSL`, ..., `SKCC_ENABLE_SPIRV_VK`; `-Wall -Wextra -Wpedantic
-Wshadow -Werror`) and runs `tests/configs_main.c`: the enabled shader
language compiles, the languages of the other backends give the "not
enabled" error. Without any `SKCC_ENABLE_*` the build must stop with the
`#error`. CI runs it on Linux and macOS.

## CI

`.github/workflows/build.yml` (GitHub Actions, on push and pull request):
debug and release builds with `./fibs`, then `./fibs run skcc-test`, on
`linux-ninja`, `macos-ninja` and `win-msvc`. The tests skip each external
oracle when it is missing or does not work on the runner: `tests/pipe.c`
probes the Metal compiler and Deno's WebGPU adapter once; on Windows all
oracles are off (the oracle commands need a POSIX shell). The corpus and
golden scripts need sokol-samples and sokol-tools and do not run on CI.
