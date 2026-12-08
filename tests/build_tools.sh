#!/bin/sh
# LLM maintained
# Builds the test oracles spirv-val, spirv-dis and glslangValidator (with the
# HLSL front end) from the sokol-tools sources into .tools/bin (not in git).
# Usage: tests/build_tools.sh
# Env: SOKOL_TOOLS_DIR (default ~/projects/sokol-tools)
set -e
EXT=${SOKOL_TOOLS_DIR:-$HOME/projects/sokol-tools}/ext
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=$ROOT/.tools
mkdir -p "$OUT/bin"
cmake -G Ninja -S "$EXT/SPIRV-Tools" -B "$OUT/build/spirv-tools" \
    -DCMAKE_BUILD_TYPE=Release \
    -DSPIRV-Headers_SOURCE_DIR="$EXT/SPIRV-Headers" \
    -DSPIRV_SKIP_TESTS=ON -DSPIRV_WERROR=OFF > /dev/null
cmake --build "$OUT/build/spirv-tools" --target spirv-val spirv-dis
cp "$OUT/build/spirv-tools/tools/spirv-val" "$OUT/build/spirv-tools/tools/spirv-dis" "$OUT/bin/"
cmake -G Ninja -S "$EXT/glslang" -B "$OUT/build/glslang" \
    -DCMAKE_BUILD_TYPE=Release -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF \
    -DENABLE_HLSL=ON -DGLSLANG_ENABLE_INSTALL=OFF > /dev/null
cmake --build "$OUT/build/glslang" --target glslang-standalone
cp "$OUT/build/glslang/StandAlone/glslang" "$OUT/bin/glslangValidator"
echo "tools in $OUT/bin"
