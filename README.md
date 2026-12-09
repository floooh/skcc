<!-- LLM maintained. -->
> [!WARNING]
> **!vibe slop alert!**

# skcc

[![build & test](https://github.com/floooh/skcc/actions/workflows/build.yml/badge.svg)](https://github.com/floooh/skcc/actions/workflows/build.yml)

A shader compiler experiment for [sokol_gfx.h](https://github.com/floooh/sokol) in C99
without dependencies. It is a minimal alternative to
[sokol-shdc](https://github.com/floooh/sokol-tools), not a replacement, and
reads the sokol-shdc input files and command line options.

Instead of glslang, SPIRV-Tools, SPIRV-Cross and Tint, skcc has its own GLSL
front end, a small SPIR-V optimizer and one code writer per target language
(about 26k lines of code).

## Status

Works for all shaders in the sokol-samples and sokol-tools test files.

- Targets: `glsl410`, `glsl430`, `glsl300es`, `glsl310es`, `hlsl4`, `hlsl5`,
  `metal_macos`, `metal_ios`, `metal_sim`, `wgsl`, `spirv_vk`
- Output formats: `sokol`, `sokol_impl`, `sokol_decl`, `sokol_zig`, `bare`,
  `bare_yaml`
- Not supported: the other language bindings (Odin, Nim, Rust, D, C3, C2,
  Jai)
- Tested by running the sokol-samples on Metal and GL (macOS) and comparing
  screenshots with the sokol-shdc builds. D3D11, Vulkan and the web
  backends are checked only with the shader validators. The sokol-zig
  examples build and run with the Zig output (macOS, Metal).

## Differences to sokol-shdc

- `--bytecode` works as in sokol-shdc: on macOS skcc runs `xcrun metal`
  and `metallib` for `metal_macos` and `metal_ios`, on Windows it loads
  `d3dcompiler_47.dll` for `hlsl4` and `hlsl5`. Other targets, and all
  targets on other hosts, get shader source. The Windows path is not
  tested yet.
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

To work in VSCode (needs the CMake Tools, C/C++ and CodeLLDB extensions):

```
./fibs config macos-vscode-debug   # also: win-vscode-debug, linux-vscode-debug
./fibs open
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
bash tests/golden.sh header     # compare the headers with sokol-shdc (also: yaml, zig)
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
src/back    GLSL, HLSL, MSL, WGSL and SPIR-V writers, bytecode
src/out     C header, Zig module, bare files, YAML
src/driver  command line and pipeline
```

The design documents are in `doc/spec/`.
