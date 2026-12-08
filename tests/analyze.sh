#!/bin/sh
# LLM maintained
# Runs the clang static analyzer over src/ and tests/, prints the warnings.
# Exit 1 when there are warnings.
# Usage: tests/analyze.sh (needs clang with --analyze, e.g. Homebrew llvm)
cd "$(dirname "$0")/.." || exit 1
CLANG=${CLANG:-$(command -v /opt/homebrew/opt/llvm/bin/clang || command -v clang)}
OUT=$(mktemp -d)
find src tests -name '*.c' | xargs -P 8 -I{} sh -c '
    "$0" --analyze -std=c99 -Isrc -Itests -DSKCC_TEST_DIR="\"$PWD/tests\"" \
        -Xclang -analyzer-output=text \
        -Xclang -analyzer-checker=core,unix,deadcode,nullability,optin.portability,security.ArrayBound,alpha.unix.cstring \
        -o /dev/null "$1" > "$2/$(echo "$1" | tr / _).txt" 2>&1' "$CLANG" {} "$OUT"
cat "$OUT"/*.txt | grep -E "(warning|error):" | sort -u > "$OUT/all"
N=$(wc -l < "$OUT/all" | tr -d ' ')
cat "$OUT/all"
echo "analyze: $N warnings (path notes in $OUT)"
[ "$N" -eq 0 ]
