# Command line

LLM maintained.

Compatible with sokol-shdc, so that build tools (fibs-utils, sokol-tools-bin
wrappers) can call skcc in place of sokol-shdc. Module: `src/app/main.c`
with argument parsing in `driver/cli`, the pipeline run and output in
`driver/driver` (it uses `_skcc_job_t` of `skcc.h`), file access in
`driver/fs`. The tool sets an allocator (out of memory: message, exit code
20) and a logger for internal errors (message, exit code 20; `skcc_setup()`).

```
skcc -i <input.glsl> -o <output> -l <slang>[:<slang>...] [options]
```

| Option | Meaning |
|--------|---------|
| `-h`, `--help` | help text |
| `-i`, `--input <path>` | input file |
| `-o`, `--output <path>` | output file (or file prefix for `bare`) |
| `-l`, `--slang <list>` | target languages, `:` separated; at most one of `hlsl4`/`hlsl5` and one of `glsl410`/`glsl430` (as sokol-shdc) |
| `-f`, `--format <fmt>` | output format, default `sokol`; the formats that are not implemented (`08-output-formats.md`) are an error |
| `-b`, `--bytecode` | HLSL bytecode on Windows, Metal bytecode on macOS, with the platform tools (`07-backends.md`); source code for the other targets |
| `-e`, `--errfmt <gcc|msvc>` | diagnostic format, default `gcc` |
| `-g`, `--genver <n>` | version number in the output header comment, default 1 (as sokol-shdc) |
| `-d`, `--dump` | not implemented: error "option '--dump' is not implemented" |
| `--ifdef` | wrap each backend in `#if defined(SOKOL_<BACKEND>)` |
| `--defines <a:b:c>` | extra preprocessor defines; each name must be an identifier (error "invalid define name 'A=1' (must be an identifier)") |
| `-m`, `--module <name>` | overrides the `@module` name (as sokol-shdc) |
| `-r`, `--reflection` | write reflection functions |
| `--save-intermediate-spirv` | write `<output>_<snippet>_<slang>.spv` files (only when the compile has no errors, as the output file) |
| `--no-log-cmdline` | no command line in the output comment |
| `--dependency-file <path>` | not implemented: error "option '--dependency-file' is not implemented" |
| `-t`, `--tmpdir <dir>` | directory for the temporary files of `--bytecode`, default: output directory |
| `-n`, `--noifdef` | obsolete, turns `--ifdef` off (as sokol-shdc) |

skcc-only options (prefix `--x-`, never used by build tools):

| Option | Meaning |
|--------|---------|
| `--x-stop-after <phase>` | stop after `input`, `lex`, `pp`, `parse`, `sema`, `lower`, `opt`, `reflect`; dump the result to stdout (`reflect`: the `bare_yaml` reflection with member lists). Without `-l` the target is glsl410 |
| `--x-no-opt` | skip the optimizer (functions stay; GLSL output rejects texture and sampler parameters) |

Files: the tool writes the output file(s) and the `.spv` files of
`--save-intermediate-spirv` only when the compile (with `--bytecode` also
the bytecode compile) has no errors. With `--x-stop-after` it writes no
output file, only the dump to stdout, and the `.spv` files from phase
`lower` on (`tests/corpus.sh`). `--bytecode` removes its temporary files.

Exit codes: 0 success, 10 user error (diagnostics printed), 20 internal error.
