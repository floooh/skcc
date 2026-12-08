#!/bin/sh
# LLM maintained
# Runs skcc up to a phase over the glslang test shaders as an outside reference.
# Selects .vert/.frag/.comp files with '#version 430'..'460' that glslang
# compiles without errors and that use only core 4.50 extensions, wraps each
# into the sokol input format and runs skcc.
# Phases from 'lower' on also run spirv-val on the SPIR-V (when it exists).
# Usage: tests/glslang_corpus.sh [phase] (default: parse)
# Env: SKCC (binary), GLSLANG_TEST_DIR, SPIRV_VAL
PHASE=${1:-parse}
SKCC=${SKCC:-$(dirname $0)/../.fibs/dist/macos-ninja-debug/skcc}
T=${GLSLANG_TEST_DIR:-$HOME/projects/sokol-tools/ext/glslang/Test}
[ -d "$T" ] || { echo "glslang test dir not found: $T (skipped)"; exit 0; }
CORE="GL_KHR_vulkan_glsl|GL_ARB_arrays_of_arrays|GL_ARB_compute_shader|GL_ARB_conservative_depth|GL_ARB_cull_distance|GL_ARB_derivative_control|GL_ARB_enhanced_layouts|GL_ARB_explicit_attrib_location|GL_ARB_explicit_uniform_location|GL_ARB_fragment_coord_conventions|GL_ARB_gpu_shader5|GL_ARB_gpu_shader_fp64|GL_ARB_sample_shading|GL_ARB_separate_shader_objects|GL_ARB_shader_bit_encoding|GL_ARB_shader_image_load_store|GL_ARB_shader_image_size|GL_ARB_shader_precision|GL_ARB_shader_storage_buffer_object|GL_ARB_shader_texture_image_samples|GL_ARB_shading_language_420pack|GL_ARB_shading_language_packing|GL_ARB_texture_cube_map_array|GL_ARB_texture_gather|GL_ARB_texture_multisample|GL_ARB_texture_query_levels|GL_ARB_texture_query_lod|GL_ARB_texture_rectangle|GL_ARB_uniform_buffer_object|GL_ARB_vertex_attrib_64bit"
# expected failures:
# - atomic_uint: glslang compiles these for the OpenGL target or with
#   the vulkan relaxed option (vk.relaxed.* files are skipped)
# - glsl.-D-U.frag, glsl.-P.frag need glslang command line defines
# - cppMerge.frag: glslang '##' quirk, skcc follows the C rule (spec 03)
# - GLSL 4.60 built-ins: 460.vert, spv.460.vert, spv.460.comp
# - OpenGL target (default-block uniforms): reflection*.vert, spv.uniformInitializer*.frag
# - several compilation units (no main or functions in another file):
#   glsl.-P.function.frag, spv.unit1.frag, spv.exportFunctions.comp
#   (link.* and iomap.* files are skipped)
# - glslang options: spv.hlslOffsets.vert (--hlsl-offsets)
# - not supported (spec 03): opaque struct members (spv.functionNestedOpaque.vert),
#   texelFetch on a texture without a sampler (spv.textureBuffer.vert)
EXPECTED="spv.atomic.comp spv.noBuiltInLoc.vert spv.460.frag atomic_uint.frag glsl.-D-U.frag glsl.-P.frag cppMerge.frag
 460.vert spv.460.vert spv.460.comp reflection.vert reflection.options.vert spv.uniformInitializer.frag
 spv.uniformInitializerStruct.frag glsl.-P.function.frag spv.unit1.frag spv.exportFunctions.comp
 spv.hlslOffsets.vert spv.functionNestedOpaque.vert spv.textureBuffer.vert"
VAL=${SPIRV_VAL:-$(dirname $0)/../.tools/bin/spirv-val}
SAVE=""
case $PHASE in lower|opt) [ -x "$VAL" ] && SAVE="--save-intermediate-spirv" ;; esac
# valid for glslang's OpenGL target, invalid SPIR-V for Vulkan (glslang makes
# the same SPIR-V): rectangle textures (SampledRect, ImageRect), arrays of
# arrays of blocks
EXPECTED_INVALID="newTexture.frag spv.image.frag spv.memoryQualifier.frag spv.newTexture.frag spv.queryL.frag spv.AofA.frag"
OUT=$(mktemp -d)
pass=0; fail=0; skip=0; expected=0; invalid=0
for f in $T/*.vert $T/*.frag $T/*.comp; do
    name=$(basename $f)
    res=$T/baseResults/$name.out
    if ! head -5 "$f" | grep -q -E '^#version 4[3-6]0'; then skip=$((skip+1)); continue; fi
    if [ ! -f "$res" ] || grep -q 'ERROR' "$res"; then skip=$((skip+1)); continue; fi
    if grep '#extension' "$f" | grep -v -E "$CORE" | grep -q .; then skip=$((skip+1)); continue; fi
    case $name in vk.relaxed.*|link*|iomap.*) skip=$((skip+1)); continue ;; esac
    if grep -q -E '#include|^[[:space:]]*@' "$f"; then skip=$((skip+1)); continue; fi
    body=$(sed 's/^#version.*$//' "$f")
    case $name in
        *.vert) printf '@vs v\n%s\n@end\n@fs f\nvoid main(){}\n@end\n@program p v f\n' "$body" > $OUT/$name.glsl ;;
        *.frag) printf '@vs v\nvoid main(){}\n@end\n@fs f\n%s\n@end\n@program p v f\n' "$body" > $OUT/$name.glsl ;;
        *.comp) printf '@cs c\n%s\n@end\n@program p c\n' "$body" > $OUT/$name.glsl ;;
    esac
    if "$SKCC" -i $OUT/$name.glsl -o $OUT/x $SAVE -l spirv_vk --x-stop-after "$PHASE" > /dev/null 2> $OUT/$name.err; then
        pass=$((pass+1))
        for s in $(ls $OUT/x_*.spv 2> /dev/null); do
            if echo "$EXPECTED_INVALID" | grep -q -w "$name"; then
                continue
            fi
            if ! "$VAL" --target-env vulkan1.0 "$s" > $OUT/val.txt 2>&1; then
                invalid=$((invalid+1))
                echo "INVALID $name ($(basename $s)): $(head -1 $OUT/val.txt)"
            fi
        done
        rm -f $OUT/x_*.spv
    elif echo "$EXPECTED" | grep -q -w "$name"; then
        expected=$((expected+1))
    else
        fail=$((fail+1)); echo "FAIL $name: $(head -1 $OUT/$name.err)"
    fi
done
rm -rf "$OUT"
echo "glslang corpus ($PHASE): pass=$pass expected-fail=$expected fail=$fail skipped=$skip${SAVE:+ invalid-spirv=$invalid}"
[ $fail -eq 0 ] && [ $invalid -eq 0 ]
