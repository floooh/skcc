// LLM maintained
// Coverage: texture lookup functions (separate textures and samplers, combined samplers).
@fs fs
layout(binding=0) uniform texture2D t2d;
layout(binding=1) uniform texture3D t3d;
layout(binding=2) uniform textureCube tcube;
layout(binding=3) uniform texture2DArray t2da;
layout(binding=4) uniform textureCubeArray tcubea;
layout(binding=5) uniform texture2DMS t2dms;
layout(binding=6) uniform itexture2D it2d;
layout(binding=7) uniform utexture1D ut1d;
layout(binding=8) uniform textureBuffer tbuf;
layout(binding=9) uniform texture2D tdepth;
layout(binding=0) uniform sampler smp;
layout(binding=1) uniform samplerShadow cmp;
layout(binding=10) uniform sampler2D combined;
layout(binding=11) uniform sampler2DShadow combined_shadow;
layout(binding=12) uniform sampler2D tex_array[3];

layout(location=0) in vec4 uv;
layout(location=0) out vec4 frag_color;

const ivec2 offsets[4] = ivec2[](ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));

vec4 sample_param(texture2D t, sampler s, vec2 p) {
    return texture(sampler2D(t, s), p);
}

void main() {
    vec4 c = texture(sampler2D(t2d, smp), uv.xy);
    c += texture(sampler2D(t2d, smp), uv.xy, 0.5);
    c += textureProj(sampler2D(t2d, smp), uv.xyz);
    c += textureProj(sampler2D(t2d, smp), uv);
    c += textureLod(sampler3D(t3d, smp), uv.xyz, 1.0);
    c += textureGrad(samplerCube(tcube, smp), uv.xyz, uv.xyz, uv.zyx);
    c += textureOffset(sampler2D(t2d, smp), uv.xy, ivec2(1, -1));
    c += textureLodOffset(sampler2D(t2d, smp), uv.xy, 2.0, ivec2(2));
    c += textureProjLod(sampler2D(t2d, smp), uv, 0.0);
    c += textureProjGradOffset(sampler2D(t2d, smp), uv.xyz, uv.xy, uv.yx, ivec2(1));
    c += texture(sampler2DArray(t2da, smp), uv.xyz);
    c += texture(samplerCubeArray(tcubea, smp), uv);
    c += texelFetch(sampler2D(t2d, smp), ivec2(uv.xy), 0);
    c += texelFetchOffset(sampler2D(t2d, smp), ivec2(uv.xy), 0, ivec2(1));
    c += texelFetch(sampler2DMS(t2dms, smp), ivec2(uv.xy), 2);
    c += vec4(texelFetch(isampler2D(it2d, smp), ivec2(3), 1));
    c += vec4(texture(usampler1D(ut1d, smp), uv.x));
    c += texelFetch(samplerBuffer(tbuf, smp), 7);
    c += textureGather(sampler2D(t2d, smp), uv.xy);
    c += textureGather(sampler2D(t2d, smp), uv.xy, 2);
    c += textureGatherOffset(sampler2D(t2d, smp), uv.xy, ivec2(1, 1), 1);
    c += textureGatherOffset(sampler2D(t2d, smp), uv.xy, ivec2(uv.zw));
    c += textureGatherOffsets(sampler2D(t2d, smp), uv.xy, offsets);
    c.x += texture(sampler2DShadow(tdepth, cmp), uv.xyz);
    c.x += textureProj(sampler2DShadow(tdepth, cmp), uv);
    c.x += textureLod(sampler2DShadow(tdepth, cmp), uv.xyz, 0.0);
    c.x += texture(samplerCubeArrayShadow(tcubea, cmp), uv, 0.5);
    c += textureGather(sampler2DShadow(tdepth, cmp), uv.xy, 0.5);
    c.x += texture(combined_shadow, uv.xyz) + texture(combined, uv.xy).x;
    c += texture(tex_array[int(uv.w) & 1], uv.xy) + texture(tex_array[2], uv.zw);
    c.xy += vec2(textureSize(sampler2D(t2d, smp), 0)) + vec2(textureSize(combined, 1));
    c.x += float(textureSize(samplerBuffer(tbuf, smp)) + textureSize(sampler2DMS(t2dms, smp)).x);
    c.xy += textureQueryLod(sampler2D(t2d, smp), uv.xy);
    c.x += float(textureQueryLevels(sampler2D(t2d, smp)) + textureSamples(sampler2DMS(t2dms, smp)));
    c += sample_param(t2d, smp, uv.xy);
    frag_color = c;
}
@end

@vs vs
layout(binding=0) uniform texture2D vtex;
layout(binding=0) uniform sampler vsmp;
layout(location=0) in vec4 pos;
layout(location=0) out vec4 uv;
void main() {
    uv = texture(sampler2D(vtex, vsmp), pos.xy) + textureOffset(sampler2D(vtex, vsmp), pos.xy, ivec2(1));
    uv.x += textureProj(sampler2D(vtex, vsmp), pos.xyz).x;
    gl_Position = pos;
}
@end

@program textures vs fs
