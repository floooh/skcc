# Milestones

LLM maintained. Update the status column when a milestone changes.

| # | Milestone | Modules | Done when | Status |
|---|-----------|---------|-----------|--------|
| 0 | Scaffold | fibs, `base/*`, `front/input`, `front/pp`, `front/lex`, CLI stub | `./fibs build` ok, tests pass, `--x-stop-after pp` works on the corpus | done (2026-12-08) |
| 1 | Parser | `front/ast`, `front/types` (type names), `front/parse`, pp completion (`##`, `#line`, `#extension`) | full GLSL 4.50 grammar (section 9) covered by tests, both corpora parse | done (2026-12-08) |
| 2 | Semantic analysis | `front/types`, `front/builtins`, `front/sema` | full GLSL 4.50 type rules and built-in table, corpus type-checks | done (2026-12-08) |
| 3 | SPIR-V | `spirv/spv`, `spirv/lower` | corpus lowers, `spirv-val` passes | done (2026-12-08) |
| 4 | First backend | `spirv/reflect`, `back/textgen`, `back/glsl`, `out/sokol` | texcube-sapp runs on GL with skcc header | done (2026-12-08) |
| 5 | Optimizer | `opt/inline`, `opt/fold`, `opt/dce` | corpus outputs have one function, `spirv-val` passes | done (2026-12-08) |
| 6 | All backends | `back/back`, `back/hlsl`, `back/msl`, `back/wgsl`, `back/spirv_vk`, `spirv/slots` | corpus outputs pass the external oracles | done (2026-12-08) |
| 7 | Parity | `out/bare`, `out/yaml`, CLI parity, corpus golden tests | sokol-samples build and run with skcc on all backends | done (2026-12-08), run check only on the macOS backends, see below |
| 8 | Zig output | `out/common`, `out/zig` | `-f sokol_zig` output matches sokol-shdc structure (other languages are out of scope for now, see `08-output-formats.md`) | done (2026-12-08) |
| 9 | Embeddable header | `skcc.h` (all compiler modules, `job`, `api`), tool in `src/` | `skcc.h` is a sokol-style single-file library without I/O (`12-api.md`), the tool output does not change, tests pass | done (2026-12-09), see below |

## Notes

- Each milestone keeps the tests green.
- Code size check at each milestone (`wc -l src/skcc.h src/*/*.[ch]`), target in `00-overview.md`.
- After each milestone: a medium-effort code review of `skcc.h` and `src/`. Fix the findings (with tests) before the next milestone starts.

## Milestone 7 result

- Golden comparison with sokol-shdc (`tests/golden.sh`): header diff=0
  (same=950, inst=26, order=75), yaml diff=0 (same=359, order=8).
- Build check: a scratch copy of sokol-samples (`~/scratch/skcc-samples`,
  the prebuilt sokol-shdc replaced by a wrapper that runs skcc) builds all
  targets for `sapp-metal-macos`, `sapp-gl-macos`, `sapp-gles-emsc` and
  `sapp-wgpu-emsc`. `sapp-wgpu-macos` fails before the shaders
  (`webgpu/webgpu.h` missing, no Dawn setup). No D3D11 or Vulkan config
  builds on macOS: HLSL and SPIR-V only have the oracles and the golden test.
- Run check: the shader samples, built twice (skcc and sokol-shdc headers)
  with a forced include (fixed frame time, stop at frame 30), window
  screenshots compared. Metal: all 74 equal except timing text (box3d,
  drawcallperf, ozz), 4 edge pixels after 30 compute simulation steps
  (computeboids, draw-indirect) and the known sdf-sapp edge pixels. GL
  (glsl410): 62 of 76 equal, the others are not built for macOS GL
  (compute), timing text, or sdf-sapp.
- Not checked at runtime: WebGL2 and WebGPU in a browser, D3D11, Vulkan.

## Milestone 8 result

- `out/common.c` holds what the C writer (`out/clang.c`, renamed from
  `out/sokol.c`) and the Zig writer share. The C header output did not
  change (golden header diff=0).
- Golden comparison (`tests/golden.sh zig`): same=238 inst=18 order=19
  diff=0.
- The sokol-zig examples (13 with shaders) build with skcc's Zig modules
  and run on Metal without validation errors; all generated declarations,
  reflection functions included, compile (`10-testing.md`).

## Milestone 9 result

- The compiler modules (`base`, `front`, `spirv`, `opt`, `back` without
  `bytecode`) moved into `skcc.h`, one section per module, private names
  with the `_skcc_` prefix (renamed by a script). The pipeline of
  `driver/driver.c` moved into the section `job`. New: the public API
  (section `api`, `12-api.md`) and its tests (`tests/skcc_api_test.c`).
- `base/fs` and `back/bytecode` moved to the tool (`src/driver/`). The
  path helpers of `base/fs` moved to `base/str` (`str_path_dirname()`,
  `str_path_join()`); the input module has no file system reader.
- Targets: `skcc-lib` removed; `skcc` and `skcc-test` are unity builds.
- Check: the old and the new `skcc` binary give the same bytes for all
  files of `sokol-samples/sapp` and `sokol-tools/test` (formats `sokol`,
  `sokol_zig`, `bare_yaml` with 7 slangs, all `--x-stop-after` dumps,
  messages and exit codes; 1188 runs, 0 differences).
- Size: `skcc.h` 25.4k lines (about 1.3k of them public API, docs and
  sokol glue), tool 2.9k lines.

