<!-- LLM maintained. -->
> [!WARNING]
> **Vibe-coding alert:** every line in this repository, including the tests
> and this README, was written by an LLM. A human gave the direction and
> reviewed the results, but did not write or read all of the code. Treat it
> as an experiment, not as production software.

# skcc

A shader compiler for [sokol_gfx.h](https://github.com/floooh/sokol), written
in plain C, with no dependencies. It is meant as a drop-in replacement for
[sokol-shdc](https://github.com/floooh/sokol-tools): same input files, same
command line, same generated headers.

sokol-shdc is built on glslang, SPIRV-Tools, SPIRV-Cross and Tint. skcc
replaces all of them with about 26k lines of C99: a GLSL front end, a small
SPIR-V optimizer and one text backend for each target language.

## Status

Works for all shaders in the sokol-samples and sokol-tools test files.

- Targets: `glsl410`, `glsl430`, `glsl300es`, `glsl310es`, `hlsl4`, `hlsl5`,
  `metal_macos`, `metal_ios`, `metal_sim`, `wgsl`, `spirv_vk`
- Output formats: `sokol`, `sokol_impl`, `sokol_decl`, `bare`, `bare_yaml`
- Not yet: `sokol_zig` (next), the other language bindings (Odin, Nim,
  Rust, D, C3, C2, Jai)
- Tested by running the sokol-samples on Metal and GL (macOS) and comparing
  screenshots with the sokol-shdc builds. D3D11, Vulkan and the web
  backends are checked only with the shader validators.

## Differences to sokol-shdc

- No bytecode. `--bytecode` is accepted, but skcc writes shader source,
  which sokol_gfx compiles at runtime.
- The generated shader code is different (it does not come from
  SPIRV-Cross), but the reflection data, slot numbers and C structs are
  the same.
- GL instance names of anonymous uniform blocks differ (`_14.mvp` instead
  of `_26.mvp`). The skcc shader code uses its own names, so this has no
  effect.
- Some `#define` lines and reflection-function branches come in a
  different order.
- When a shader uses a feature that the target lacks (for example storage
  buffers in `glsl410`), skcc writes the code and gives a warning.
  sokol-shdc writes it without a warning.
- Error messages use the same text where possible, but skcc can report
  more than one error and gives the line of the declaration.

## Build

Needs a C compiler, CMake and Deno (for the [fibs](https://github.com/floooh/fibs) build tool):

```
./fibs config macos-ninja-debug
./fibs build
```

## Usage

```
skcc -i shader.glsl -o shader.glsl.h -l glsl410:metal_macos:hlsl5:wgsl
```

All sokol-shdc options work, see `skcc --help`.

## Tests

```
./fibs run skcc-test            # unit tests
bash tests/corpus.sh glsl       # compile the sample shaders, check with glslangValidator
bash tests/golden.sh header     # compare the headers with sokol-shdc
```

The corpus and golden tests expect sokol-samples and sokol-tools next to
each other in `~/projects/`. `bash tests/build_tools.sh` builds
glslangValidator and spirv-val from the sokol-tools sources into
`.tools/bin`. The golden test needs a sokol-shdc binary (`SOKOL_SHDC`).

## Code

```
src/base    arena, strings, files, diagnostics
src/front   input tags, preprocessor, lexer, parser, type checker
src/spirv   SPIR-V module, GLSL to SPIR-V, reflection, bind slots
src/opt     inlining, constant folding, dead code removal
src/back    GLSL, HLSL, MSL, WGSL and SPIR-V writers
src/out     C header, bare files, YAML
src/driver  command line and pipeline
```

The design documents are in `.claude/spec/`.
