# skcc: overview

LLM maintained.

skcc is an experimental shader cross-compiler for sokol_gfx.h, a minimal
alternative to sokol-shdc (not a replacement).

It has two parts:

- `src/skcc.h`: the compiler as an embeddable single-file C library (sokol/stb
  style). All input and output in memory: annotated GLSL in, shader source
  code (SPIR-V binary for `spirv_vk`) and reflection data out, as
  `skcc_shader_t` or, with `SKCC_SOKOL_GLUE`, as `sg_shader_desc`
  (`12-api.md`).
- `skcc`: the sokol-shdc compatible command line tool (`src/`). It adds file
  access, the output formats (`08-output-formats.md`) and the bytecode
  compilers of `--bytecode` (`07-backends.md`).

## Goals

- Read the sokol-shdc input format: annotated GLSL 450 (see `02-input-format.md`).
- Accept the complete Vulkan-flavoured GLSL 4.50 language for the vertex,
  fragment and compute stages (see `03-glsl-language.md`).
- Write the sokol-shdc output formats. A program that uses a sokol-shdc
  generated header must compile and run with the skcc generated header
  without source changes.
- Target the sokol-shdc shader languages: glsl410, glsl430, glsl300es,
  glsl310es, hlsl4, hlsl5, metal_macos, metal_ios, metal_sim, wgsl, spirv_vk.
- No external dependencies. Only the C standard library.
- Small code base. Target: below 25k lines of C in `skcc.h`, tests not counted.
- Written in C99 (C11 on MSVC), see `01-conventions.md`.
- SPIR-V is the intermediate format. All backends read SPIR-V.
- Minimal optimizer: inlining, constant folding, dead code elimination.

## Non-goals

- Tessellation and geometry stages, and GLSL extensions that are not core
  in GLSL 4.50.
- Reading SPIR-V from other compilers. The backends accept only the SPIR-V
  subset that skcc writes (`04-spirv-ir.md`).
- Own bytecode writers (DXBC, metallib). `--bytecode` runs the platform
  tools instead, as sokol-shdc (`07-backends.md`).
- Output text identical to SPIRV-Cross or Tint. The output must be correct,
  readable and compile with the target compiler. It does not have to match.
- Advanced optimization (register allocation, mem2reg, loop transforms).

## Pipeline

```
 .glsl source (in memory, @include through a callback)
    |
 front/input     tags, @include, @block, line map        -> snippets, programs
    |
 (per snippet and per target language family: GLSL, HLSL, MSL, WGSL)
    |
 front/lex       tokenizer                               -> tokens
 front/pp        GLSL preprocessor                       -> token stream
 front/parse     recursive descent parser                -> AST
 front/sema      types, overloads, builtins, checks      -> typed AST
 spirv/lower     AST to SPIR-V                           -> spv module
    |
 opt/inline, opt/fold, opt/dce                           -> spv module
    |
 spirv/reflect   interface, resources, bind slots        -> reflection
    |
 back/glsl | back/hlsl | back/msl | back/wgsl | spirv binary
 (text backends share back/textgen)
    |
 api             skcc_shader(), skcc_shader_desc()       -> skcc.h result
    |
 (command line tool only)
 out/clang (C header), out/zig, out/bare, out/yaml, ...           -> output file(s)
```

The section `job` of `skcc.h` runs the pipeline up to the backends (for
`skcc_compile()` and the command line tool).

The preprocessor runs once per target language family, because the input
can test `SOKOL_GLSL`, `SOKOL_HLSL`, `SOKOL_MSL` and `SOKOL_WGSL`. The
families run in a fixed order, and the job stops after the first family
with errors, as sokol-shdc does: an error in the common code is reported
once, not once per family. The backends run for each target language; a
backend message with the same text and line as an earlier message (for
example an error of the shared textgen for `glsl410` and `glsl300es`) is
not added again.

## Spec files

| File | Content |
|------|---------|
| `01-conventions.md` | C style, module rules, memory, errors |
| `02-input-format.md` | tags, include rules, line mapping, error messages |
| `03-glsl-language.md` | accepted GLSL language |
| `04-spirv-ir.md` | SPIR-V subset and in-memory IR |
| `05-optimizer.md` | inline, fold, dce |
| `06-reflection.md` | reflection data, bind slots, resource rules |
| `07-backends.md` | per target language rules |
| `08-output-formats.md` | generated files |
| `09-cli.md` | command line |
| `10-testing.md` | test strategy |
| `11-milestones.md` | order of work, status |
| `12-api.md` | public API of `skcc.h` |
