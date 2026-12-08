// LLM maintained
// Coverage: storage images, image atomics, image queries.
@cs cs
layout(local_size_x=8, local_size_y=8) in;
layout(binding=0, rgba8) uniform readonly image2D src;
layout(binding=1, rgba16f) uniform writeonly image2D dst;
layout(binding=2, r32ui) uniform coherent uimage2D counter;
layout(binding=3, r32i) uniform iimage3D volume;
layout(binding=4, rg32f) uniform image2DArray layers;
layout(binding=5, r32f) uniform image1D line;
layout(binding=6) uniform writeonly image2D unformatted;

void store_param(writeonly image2D img, ivec2 p, vec4 v) {
    imageStore(img, p, v);
}

void main() {
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    vec4 c = imageLoad(src, p);
    ivec2 size = imageSize(src);
    c.x += float(size.x) + float(imageSize(volume).z);
    uint n = imageAtomicAdd(counter, p, 1u);
    n += imageAtomicCompSwap(counter, p, 0u, 5u);
    int m = imageAtomicMax(volume, ivec3(p, 0), 3) + imageAtomicExchange(volume, ivec3(1), 7);
    vec4 l = imageLoad(layers, ivec3(p, 1));
    imageStore(layers, ivec3(p, 0), l * 0.5);
    float f = imageAtomicExchange(line, p.x, 1.0);
    imageStore(dst, p, c + vec4(float(n + uint(m)) + f));
    imageStore(unformatted, p, c);
    store_param(unformatted, p + 1, c);
}
@end

@program images cs
