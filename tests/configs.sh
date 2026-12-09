#!/bin/sh
# LLM maintained
# Builds src/skcc.h with each backend alone (SKCC_ENABLE_*) and runs
# tests/configs_main.c: the enabled shader language compiles, the others give
# the 'not enabled' error. Warnings are errors. Without any SKCC_ENABLE_*
# the build must fail with the #error. With <iso646.h> included first, the
# build must work. Exit 1 on a failure.
# Usage: tests/configs.sh
# Env: CC (default: cc)
cd "$(dirname "$0")/.." || exit 1
CC=${CC:-cc}
OUT=$(mktemp -d)
FLAGS="-std=c99 -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-parameter -Werror -Isrc"
FAIL=0
for B in GLSL HLSL MSL WGSL SPIRV_VK; do
    LOG="$OUT/$B.txt"
    # shellcheck disable=SC2086
    if $CC $FLAGS -DSKCC_ENABLE_$B -o "$OUT/$B" tests/configs_main.c -lm > "$LOG" 2>&1 && "$OUT/$B" >> "$LOG" 2>&1; then
        echo "configs: SKCC_ENABLE_$B: ok"
    else
        echo "configs: SKCC_ENABLE_$B: FAILED"
        cat "$LOG"
        FAIL=1
    fi
done
# shellcheck disable=SC2086
if $CC $FLAGS -fsyntax-only tests/configs_main.c > "$OUT/none.txt" 2>&1; then
    echo "configs: no backend: FAILED (the build must stop with the #error)"
    FAIL=1
elif grep -q "define at least one of SKCC_ENABLE_" "$OUT/none.txt"; then
    echo "configs: no backend: ok (#error)"
else
    echo "configs: no backend: FAILED (other error)"
    cat "$OUT/none.txt"
    FAIL=1
fi
# <iso646.h> before the implementation: no 'and', 'or', 'not', ... identifiers
ALL="-DSKCC_ENABLE_GLSL -DSKCC_ENABLE_HLSL -DSKCC_ENABLE_MSL -DSKCC_ENABLE_WGSL -DSKCC_ENABLE_SPIRV_VK"
# shellcheck disable=SC2086
if $CC $FLAGS $ALL -include iso646.h -fsyntax-only tests/configs_main.c > "$OUT/iso646.txt" 2>&1; then
    echo "configs: iso646.h: ok"
else
    echo "configs: iso646.h: FAILED"
    cat "$OUT/iso646.txt"
    FAIL=1
fi
exit $FAIL
