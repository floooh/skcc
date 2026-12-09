#!/bin/sh
# LLM maintained
# Runs the clang static analyzer over the translation units: the command line
# tool (src/app/main.c), the tests (tests/main.c) and src/skcc.h alone (all
# backends, with SKCC_SOKOL_GLUE when a sokol_gfx.h is found). Prints the warnings, exit 1
# when there are warnings.
# Usage: tests/analyze.sh (needs clang with --analyze, e.g. Homebrew llvm)
# Env: CLANG, SKCC_SOKOL_DIR (default: ~/projects/sokol)
cd "$(dirname "$0")/.." || exit 1
CLANG=${CLANG:-$(command -v /opt/homebrew/opt/llvm/bin/clang || command -v clang)}
SOKOL=${SKCC_SOKOL_DIR:-$HOME/projects/sokol}
OUT=$(mktemp -d)
CHECKERS=core,unix,deadcode,nullability,optin.portability,security.ArrayBound,alpha.unix.cstring
# skcc.h alone, as a user compiles it
ENABLE='#define SKCC_ENABLE_GLSL\n#define SKCC_ENABLE_HLSL\n#define SKCC_ENABLE_MSL\n#define SKCC_ENABLE_WGSL\n#define SKCC_ENABLE_SPIRV_VK\n'
if [ -f "$SOKOL/sokol_gfx.h" ]; then
    printf "#include \"sokol_gfx.h\"\n#define SKCC_SOKOL_GLUE\n${ENABLE}#define SKCC_IMPL\n#include \"skcc.h\"\n" > "$OUT/header.c"
    TEST_SOKOL="-DSKCC_TEST_SOKOL -I$SOKOL"
else
    printf "${ENABLE}#define SKCC_IMPL\n#include \"skcc.h\"\n" > "$OUT/header.c"
    TEST_SOKOL=""
fi
for f in src/app/main.c tests/main.c "$OUT/header.c"; do
    # shellcheck disable=SC2086
    "$CLANG" --analyze -std=c99 -Isrc -Itests -I"$SOKOL" -DSKCC_TEST_DIR="\"$PWD/tests\"" $TEST_SOKOL \
        -Xclang -analyzer-output=text -Xclang -analyzer-checker=$CHECKERS \
        -o /dev/null "$f" > "$OUT/$(echo "$f" | tr / _).txt" 2>&1 &
done
wait
cat "$OUT"/*.txt | grep -E "(warning|error):" | sort -u > "$OUT/all"
N=$(wc -l < "$OUT/all" | tr -d ' ')
cat "$OUT/all"
echo "analyze: $N warnings (path notes in $OUT)"
[ "$N" -eq 0 ]
