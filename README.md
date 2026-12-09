<!-- LLM maintained. -->
> [!WARNING]
> **!!! vibe alert !!!**

# skcc

[![build & test](https://github.com/floooh/skcc/actions/workflows/build.yml/badge.svg)](https://github.com/floooh/skcc/actions/workflows/build.yml)

A shader compiler experiment for [sokol_gfx.h](https://github.com/floooh/sokol) in C99
without dependencies. It is a minimal alternative to
[sokol-shdc](https://github.com/floooh/sokol-tools), not a replacement, and
reads the sokol-shdc input files and command line options.

The compiler is a single-file library, [src/skcc.h](src/skcc.h), that you can embed
in your own program (for example to compile shaders at runtime). The
`skcc` command line tool is built on top of it.

Instead of glslang, SPIRV-Tools, SPIRV-Cross and Tint, skcc has its own GLSL
front end, a small SPIR-V optimizer and one code writer per target language
(about 25k lines of code in `src/skcc.h`, 3k in the command line tool).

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

The command line tool needs only a C compiler. These scripts build it into
`build/` (release, no cmake or fibs):

```
./build_macos.sh        # system compiler (Xcode command line tools)
./build_linux.sh        # cc, or $CC
build_win.cmd           # MSVC, from a Visual Studio Developer Command Prompt
```

For development (tool and tests), with a C compiler, CMake and Deno (for
the [fibs](https://github.com/floooh/fibs) build tool):

```
./fibs config macos-ninja-debug
./fibs build
./fibs run skcc-test
```

To work in VSCode (needs the CMake Tools, C/C++ and CodeLLDB extensions):

```
./fibs config macos-vscode-debug   # also: win-vscode-debug, linux-vscode-debug
./fibs open
```

## Use from a fibs project

Two fibs modules, which can also be imported together:

- `fibs-skcc-lib.ts`: `skcc.h` as the interface target `skcc-lib` (include
  directory `src/`)
- `fibs-skcc-tool.ts`: the command `fibs skcc install` and the job
  `sokolskcc`, which compiles a shader into a C header (like the job
  `sokolshdc` of sokol-shdc)

```ts
c.addImport({
    name: 'skcc',
    url: 'https://github.com/floooh/skcc',
    files: ['fibs-skcc-lib.ts', 'fibs-skcc-tool.ts'],
});
```

`fibs skcc install` builds the tool with the host release config and
copies it to `.fibs/sdks/skcc/`. The job uses this binary and warns when
it is missing or older than the import. Add the job to a target:

```ts
t.addJob({ job: 'sokolskcc', args: { src: 'shader.glsl' } });
```

Job arguments: `src`, `out`, `srcDir`, `outDir`, `slang`, `fmt`,
`defines`, `module`, `reflection`, `errfmt` (run `fibs list jobs`).

`fibs.ts` is only for local development.

## Usage

Command line tool:

```
skcc -i shader.glsl -o shader.glsl.h -l glsl410:metal_macos:hlsl5:wgsl
```

All sokol-shdc options work, see `skcc --help`.

Library (see the comment at the top of `src/skcc.h`):

```c
#include "sokol_gfx.h"
#define SKCC_SOKOL_GLUE
#define SKCC_ENABLE_MSL
#define SKCC_IMPL
#include "skcc.h"

skcc_setup(&(skcc_desc_t){ .logger.func = slog_func });
if (skcc_compile(&(skcc_compile_desc_t){
    .source = glsl_source,
    .slangs = { .metal_macos = true },
})) {
    sg_shader shd = sg_make_shader(skcc_shader_desc("prog", sg_query_backend()));
} else {
    // compile errors and warnings are not logged
    for (int i = 0; i < skcc_num_messages(); i++) {
        const skcc_message_t m = skcc_message(i);
        printf("%s:%d:%d: %s\n", m.path, m.line, m.column, m.text);
    }
}
skcc_shutdown();
```

`SKCC_ENABLE_GLSL`, `SKCC_ENABLE_HLSL`, `SKCC_ENABLE_MSL`,
`SKCC_ENABLE_WGSL` and `SKCC_ENABLE_SPIRV_VK` select the backends that are
compiled in (at least one). Without `SKCC_SOKOL_GLUE`, `skcc_shader()`
returns the same data in skcc's own structs. The library does no file I/O: `@include` files come from a
callback. It does not have the output formats of the command line tool
(C header, Zig, bare, YAML) or `--bytecode`.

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
src/skcc.h  the compiler: input tags, preprocessor, lexer, parser, type
            checker, GLSL to SPIR-V, optimizer, reflection, bind slots,
            GLSL/HLSL/MSL/WGSL/SPIR-V writers, public API
src/driver  command line, pipeline run, files, bytecode tools
src/out     C header, Zig module, bare files, YAML
src/app     main(), unity build
```

The design documents are in `doc/spec/`.

## License

zlib/libpng, see [LICENSE](LICENSE).
