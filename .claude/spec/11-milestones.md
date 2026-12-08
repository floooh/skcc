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
| 7 | Parity | `out/bare`, `out/yaml`, CLI parity, corpus golden tests | sokol-samples build and run with skcc on all backends | open |
| 8 | Zig output | `out/zig` | `-f sokol_zig` output matches sokol-shdc structure (other languages are out of scope for now, see `08-output-formats.md`) | open |

## Notes

- Each milestone keeps the tests green.
- Code size check at each milestone (`wc -l src/*/*.[ch]`), target in `00-overview.md`.
- After each milestone: a medium-effort code review of `src/`. Fix the findings (with tests) before the next milestone starts.
