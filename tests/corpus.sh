#!/bin/sh
# LLM maintained
# Runs skcc up to a phase over the sokol shader corpora.
# Usage: tests/corpus.sh [phase] (default: parse)
# Env: SKCC (binary), SOKOL_SAMPLES_DIR, SOKOL_TOOLS_DIR
PHASE=${1:-parse}
SKCC=${SKCC:-$(dirname $0)/../.fibs/dist/macos-ninja-debug/skcc}
SAMPLES=${SOKOL_SAMPLES_DIR:-$HOME/projects/sokol-samples}
TOOLS=${SOKOL_TOOLS_DIR:-$HOME/projects/sokol-tools}
# files with an expected error (name: reason)
EXPECTED="compute_int64.glsl"   # GL_ARB_gpu_shader_int64 is not supported yet (spec 03)
TMP=$(mktemp)
pass=0; fail=0; expected=0
for f in $SAMPLES/sapp/*.glsl $TOOLS/test/*.glsl $TOOLS/test/sapp/*.glsl; do
    [ -f "$f" ] || continue
    if "$SKCC" -i "$f" -l glsl410:hlsl5:metal_macos:wgsl:spirv_vk --x-stop-after "$PHASE" > /dev/null 2> "$TMP"; then
        pass=$((pass+1))
    elif echo "$EXPECTED" | grep -q -w "$(basename $f)"; then
        expected=$((expected+1))
    else
        fail=$((fail+1))
        echo "FAIL $f"
        head -3 "$TMP"
    fi
done
rm -f "$TMP"
echo "corpus ($PHASE): pass=$pass expected-fail=$expected fail=$fail"
[ $fail -eq 0 ]
