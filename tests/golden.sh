#!/bin/sh
# LLM maintained
# Golden comparison with sokol-shdc over the sokol shader corpora, see
# .claude/spec/10-testing.md.
# Mode 'header' (default): -f sokol --reflection, one slang per run; the
# comment block, shader arrays and bytecode/source lines are not compared.
# Mode 'yaml': -f bare_yaml (with and without --reflection), all families
# in one run, then the other slangs.
# Known differences, counted apart: 'inst' (only GL instance names '_<id>'
# of anonymous uniform blocks), 'order' (same lines in another order).
# Usage: tests/golden.sh [header|yaml]
# Env: SKCC, SOKOL_SHDC, SOKOL_SAMPLES_DIR, SOKOL_TOOLS_DIR, SLANGS, KEEP (dir for diff files)
MODE=${1:-header}
SKCC=${SKCC:-$(dirname $0)/../.fibs/dist/macos-ninja-debug/skcc}
SHDC=${SOKOL_SHDC:-$HOME/projects/sokol-tools/.fibs/dist/macos-make-release/sokol-shdc}
SAMPLES=${SOKOL_SAMPLES_DIR:-$HOME/projects/sokol-samples}
TOOLS=${SOKOL_TOOLS_DIR:-$HOME/projects/sokol-tools}
if [ ! -x "$SHDC" ]; then
    echo "golden: sokol-shdc not found (SOKOL_SHDC), skipped"
    exit 0
fi
O=$(mktemp -d)
same=0; inst=0; order=0; diff=0; both_err=0; err_skcc=0; err_shdc=0

# header lines to compare
filt_header() {
    awk '/^\/\*/{c=1} !c && !/^static const uint8_t .*_(source|bytecode)_/ && !/^    0x/ && !/^};$/ && !/^$/ && !/bytecode\.(ptr|size)|\.source = /{print} /\*\//{c=0}' "$1"
}
# yaml lines to compare: relative paths, no instance names, no stray ';' of sokol-shdc
filt_yaml() {
    sed "s|$2/x_|X_|; /inst_name: _[0-9]/d; s/;\$//" "$1"
}
# compares $O/a.f and $O/b.f, $1: name
classify() {
    if cmp -s $O/a.f $O/b.f; then
        same=$((same+1)); return
    fi
    sed 's/"_[0-9]*\./"_N./' $O/a.f > $O/a.i; sed 's/"_[0-9]*\./"_N./' $O/b.f > $O/b.i
    if cmp -s $O/a.i $O/b.i; then
        inst=$((inst+1))
    elif [ "$(sort $O/a.i)" = "$(sort $O/b.i)" ]; then
        order=$((order+1))
    else
        diff=$((diff+1))
        echo "DIFF $1 ($(diff $O/a.i $O/b.i | grep -c '^[<>]') lines)"
        if [ -n "$KEEP" ]; then
            mkdir -p "$KEEP"; cp $O/a.f "$KEEP/$1.shdc"; cp $O/b.f "$KEEP/$1.skcc"
        fi
    fi
}
# runs both tools: $1 name, then the arguments without -o
run() {
    n=$1; shift
    rm -rf $O/a $O/b; mkdir -p $O/a $O/b
    "$SHDC" -o $O/a/x "$@" > $O/a.log 2>&1; ra=$?
    "$SKCC" -o $O/b/x "$@" > $O/b.log 2>&1; rb=$?
    if [ $ra -ne 0 ] && [ $rb -ne 0 ]; then both_err=$((both_err+1)); return 1; fi
    if [ $ra -ne 0 ]; then err_shdc=$((err_shdc+1)); echo "SHDC-ERR $n: $(head -1 $O/a.log)"; return 1; fi
    if [ $rb -ne 0 ]; then err_skcc=$((err_skcc+1)); echo "SKCC-ERR $n: $(head -1 $O/b.log)"; return 1; fi
    return 0
}
FILES="$SAMPLES/sapp/*.glsl $TOOLS/test/*.glsl"
case $MODE in
header)
    for sl in ${SLANGS:-glsl410 glsl430 glsl300es glsl310es hlsl4 hlsl5 metal_macos metal_ios metal_sim wgsl spirv_vk}; do
        for f in $FILES; do
            n=$(basename $f .glsl)_$sl
            run $n -i $f -l $sl --reflection --no-log-cmdline || continue
            filt_header $O/a/x > $O/a.f; filt_header $O/b/x > $O/b.f
            classify $n
        done
    done ;;
yaml)
    for v in "glsl430:hlsl5:metal_macos:wgsl:spirv_vk --reflection" "glsl430:hlsl5:metal_macos:wgsl:spirv_vk" \
             "glsl410:glsl300es:hlsl4:metal_ios:metal_sim --reflection" "glsl310es"; do
        for f in $FILES; do
            n="$(basename $f .glsl) ($v)"
            run "$n" -i $f -f bare_yaml -l $v || continue
            filt_yaml $O/a/x_*reflection.yaml $O/a > $O/a.f; filt_yaml $O/b/x_*reflection.yaml $O/b > $O/b.f
            classify "$n"
            (cd $O/a && ls) > $O/a.l; (cd $O/b && ls) > $O/b.l
            cmp -s $O/a.l $O/b.l || { diff=$((diff+1)); echo "FILES $n"; }
        done
    done ;;
*) echo "golden: unknown mode '$MODE'"; exit 10 ;;
esac
rm -rf $O
echo "golden ($MODE): same=$same inst=$inst order=$order diff=$diff both-err=$both_err err-skcc=$err_skcc err-shdc=$err_shdc"
[ $diff -eq 0 ]
