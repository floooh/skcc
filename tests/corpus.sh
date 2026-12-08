#!/bin/sh
# LLM maintained
# Runs skcc up to a phase over the sokol shader corpora.
# Phases from 'lower' on also run spirv-val on the SPIR-V (when it exists).
# Usage: tests/corpus.sh [phase] (default: parse)
# Env: SKCC (binary), SOKOL_SAMPLES_DIR, SOKOL_TOOLS_DIR, SPIRV_VAL
PHASE=${1:-parse}
SKCC=${SKCC:-$(dirname $0)/../.fibs/dist/macos-ninja-debug/skcc}
SAMPLES=${SOKOL_SAMPLES_DIR:-$HOME/projects/sokol-samples}
TOOLS=${SOKOL_TOOLS_DIR:-$HOME/projects/sokol-tools}
# files with an expected error (name: reason)
EXPECTED="compute_int64.glsl"   # GL_ARB_gpu_shader_int64 is not supported yet (spec 03)
VAL=${SPIRV_VAL:-$(dirname $0)/../.tools/bin/spirv-val}
SAVE=""
case $PHASE in lower|opt) [ -x "$VAL" ] && SAVE="--save-intermediate-spirv" ;; esac
TMP=$(mktemp)
OUT=$(mktemp -d)
pass=0; fail=0; expected=0; invalid=0
for f in $(dirname $0)/glsl/*.glsl $SAMPLES/sapp/*.glsl $TOOLS/test/*.glsl $TOOLS/test/sapp/*.glsl; do
    [ -f "$f" ] || continue
    if "$SKCC" -i "$f" -o "$OUT/x" $SAVE -l glsl410:hlsl5:metal_macos:wgsl:spirv_vk --x-stop-after "$PHASE" > /dev/null 2> "$TMP"; then
        pass=$((pass+1))
        for s in $(ls $OUT/x_*.spv 2> /dev/null); do
            if ! "$VAL" --target-env vulkan1.0 "$s" > "$TMP" 2>&1; then
                invalid=$((invalid+1))
                echo "INVALID $f ($(basename $s))"
                head -4 "$TMP"
            fi
        done
        rm -f $OUT/x_*.spv
    elif echo "$EXPECTED" | grep -q -w "$(basename $f)"; then
        expected=$((expected+1))
    else
        fail=$((fail+1))
        echo "FAIL $f"
        head -3 "$TMP"
    fi
done
rm -rf "$TMP" "$OUT"
echo "corpus ($PHASE): pass=$pass expected-fail=$expected fail=$fail${SAVE:+ invalid-spirv=$invalid}"
[ $fail -eq 0 ] && [ $invalid -eq 0 ]
