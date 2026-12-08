# skcc: agent instructions

LLM maintained. The whole project is LLM generated and LLM maintained.

skcc is an experimental shader cross-compiler for sokol_gfx.h, a minimal
alternative to sokol-shdc (not a replacement). Read the specs in `doc/spec/` before you change code:
start with `00-overview.md` and `01-conventions.md`, then the spec of
the module you work on. `11-milestones.md` has the order of work and status.

## Rules

- Follow `doc/spec/01-conventions.md` (layout, C style, memory, errors).
- No external dependencies. Only the C standard library.
- One `.h`/`.c` pair per module, `src/<group>/<module>.{h,c}`, one directory
  level under `src/`.
- Each module change comes with tests in `tests/<group>_<module>_test.c`.
- Keep the specs in step with the code. When the code differs from a spec,
  change the spec in the same change, or ask.
- Update the status in `11-milestones.md` when a milestone changes.
- Comments: short, Simplified Technical English.
- Every new file starts with `// LLM maintained` (or `LLM maintained.` in Markdown).
- Commit finished chunks of work when the build and tests pass (user request, 2026-12-08). Never push.

## Build and test

```
./fibs config macos-ninja-debug   # once (warnings are errors in debug)
./fibs build
./fibs run skcc-test [filter]
./fibs run skcc -- -i <file.glsl> -l glsl410 --x-stop-after pp
```

Static analysis: run `bash tests/analyze.sh` (clang static analyzer over
`src/` and `tests/`) after each milestone and before a code review. It must
report 0 warnings. Fix a real finding. For a false positive, add the
`SKCC_ASSERT()` for the invariant that the analyzer cannot see.

## References

- sokol-shdc source: `~/projects/sokol-tools/src/shdc/` (behaviour reference).
- sokol-shdc docs: `~/projects/sokol-tools/docs/sokol-shdc.md`.
- sokol-shdc binary (test oracle): `sokol-tools-bin` in
  `~/projects/sokol-samples/.fibs/imports/sokol-tools-bin/bin/<platform>/`.
- Corpus: `~/projects/sokol-samples/sapp/*.glsl`.
