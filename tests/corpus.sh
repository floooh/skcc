#!/bin/sh
# LLM maintained
# Runs skcc up to a phase over the sokol shader corpora.
# Phases from 'lower' on also run spirv-val on the SPIR-V (when it exists).
# Phases 'glsl', 'hlsl', 'msl', 'wgsl' and 'spirv' run the full pipeline (-f bare)
# for the targets of the language and check each output with the oracle
# (glslangValidator, glslangValidator -D, xcrun metal, naga or Deno WebGPU,
# spirv-val --target-env vulkan1.0); "not supported
# by <slang>" errors and warnings count as unsupported, not as failures.
# Usage: tests/corpus.sh [phase] (default: parse)
# Env: SKCC (binary), SOKOL_SAMPLES_DIR, SOKOL_TOOLS_DIR, SPIRV_VAL, GLSLANG, NAGA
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
# old copy without bindings, sokol-shdc fails too (by path: sapp has a valid copy)
OLD_TEXCUBE="$TOOLS/test/texcube-sapp.glsl"
case $PHASE in reflect|glsl|hlsl|msl|wgsl|spirv)
    # reflection errors on purpose (sokol-shdc fails too, or skcc coverage of rejected features)
    EXPECTED="$EXPECTED blocks.glsl images.glsl io.glsl textures.glsl bind_limits_exceeded_pairs.glsl
        bind_limits_exceeded_samplers.glsl bind_limits_exceeded_ub.glsl bind_limits_exceeded_views.glsl
        issue_104.glsl issue_109.glsl issue_141.glsl issue_86.glsl ssbo.glsl" ;;
esac
case $PHASE in
    glsl) SLANGS="glsl410 glsl430 glsl300es glsl310es" ;;
    hlsl) SLANGS="hlsl4 hlsl5" ;;
    msl) SLANGS="metal_macos metal_ios" ;;
    wgsl) SLANGS="wgsl" ;;
    spirv) SLANGS="spirv_vk" ;;
    *) SLANGS="" ;;
esac
GLSLANG=${GLSLANG:-$(dirname $0)/../.tools/bin/glslangValidator}
NAGA=${NAGA:-$(dirname $0)/../.tools/bin/naga}
# oracle check: file stage slang
check() {
    case $PHASE in
        glsl) "$GLSLANG" -S $2 "$1" ;;
        hlsl) "$GLSLANG" -D -V -e main -S $2 -o /dev/null "$1" ;;
        msl) case $3 in metal_macos) sdk=macosx; std=macos-metal1.2 ;; *) sdk=iphoneos; std=ios-metal2.0 ;; esac
             xcrun -sdk $sdk metal -std=$std -c "$1" -o /dev/null ;;
        wgsl) if [ -x "$NAGA" ]; then "$NAGA" "$1"
              elif command -v deno > /dev/null; then deno run --unstable-webgpu --allow-read $(dirname $0)/wgsl_check.js "$1"; fi ;;
        spirv) "$VAL" --target-env vulkan1.0 "$1" ;;
    esac
}
if [ -n "$SLANGS" ]; then
    pass=0; fail=0; unsup=0; bad=0
    for f in $(dirname $0)/glsl/*.glsl $SAMPLES/sapp/*.glsl $TOOLS/test/*.glsl $TOOLS/test/sapp/*.glsl; do
        [ -f "$f" ] || continue
        echo "$EXPECTED" | grep -q -w "$(basename $f)" && continue
        [ "$f" = "$OLD_TEXCUBE" ] && continue
        for sl in $SLANGS; do
            rm -f $OUT/x_*
            if "$SKCC" -i "$f" -o "$OUT/x" -f bare -l $sl > /dev/null 2> "$TMP"; then
                if grep -q "is not supported by $sl" "$TMP"; then
                    # runtime feature warning: code is written, the oracle would reject it
                    unsup=$((unsup+1))
                    continue
                fi
                pass=$((pass+1))
                for s in $(ls $OUT/x_* 2> /dev/null); do
                    case $s in *_vertex*) st=vert ;; *_fragment*) st=frag ;; *) st=comp ;; esac
                    if ! check "$s" $st $sl > "$TMP" 2>&1; then
                        bad=$((bad+1))
                        echo "BAD $f ($(basename $s))"
                        grep -m3 -i error "$TMP"
                    fi
                done
            elif grep -q "is not supported by $sl" "$TMP"; then
                unsup=$((unsup+1))
            else
                fail=$((fail+1))
                echo "FAIL $f ($sl)"
                head -3 "$TMP"
            fi
        done
    done
    rm -rf "$TMP" "$OUT"
    echo "corpus ($PHASE): pass=$pass unsupported=$unsup fail=$fail invalid-$PHASE=$bad"
    [ $fail -eq 0 ] && [ $bad -eq 0 ]
    exit $?
fi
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
    elif [ "$PHASE" = "reflect" ] && [ "$f" = "$OLD_TEXCUBE" ]; then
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
