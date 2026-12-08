// LLM maintained
// Coverage: stage interfaces, io blocks, automatic locations, built-in
// redeclarations, execution modes, specialization constants.
@vs vs
layout(constant_id=0) const int k_count = 4;
layout(constant_id=1) const bool k_flip = false;
layout(constant_id=2) const float k_scale = 1.5;

struct vtx_t {
    vec2 uv;
    float w;
};

in vec4 position;
in mat2 rot;
layout(location=7) in vec3 normal;
in vec2 texcoord;
out vec4 color;
out vtx_t vtx;
out block_t {
    vec3 n;
    flat int id;
    layout(component=1) float extra;
} outb;
invariant gl_Position;
out float gl_ClipDistance[2];

void main() {
    float s = k_flip ? -k_scale : k_scale;
    vec4 p = position * s * float(k_count + 1);
    p.xy = rot * p.xy;
    color = vec4(normal, 1.0);
    vtx.uv = texcoord;
    vtx.w = p.w;
    outb.n = normal;
    outb.id = gl_InstanceIndex;
    outb.extra = 1.0;
    gl_ClipDistance[0] = p.x;
    gl_ClipDistance[1] = p.y;
    gl_Position = p;
}
@end

@fs fs
layout(early_fragment_tests) in;
layout(depth_greater) out float gl_FragDepth;
in vec4 color;
in vtx_t {
    vec2 uv;
    float w;
} vtx;
in block_t {
    vec3 n;
    flat int id;
    layout(component=1) float extra;
} inb;
layout(location=0) out vec4 frag_color;
layout(location=1) out vec4 frag_extra;
void main() {
    frag_color = color + vec4(vtx.uv, vtx.w, inb.extra) + vec4(inb.n, float(inb.id));
    frag_extra = vec4(gl_ClipDistance[1]);
    gl_FragDepth = gl_FragCoord.z + 0.1;
}
@end

@cs cs
layout(local_size_x_id=3, local_size_y=2) in;
layout(constant_id=4) const uint k_items = 64;
layout(binding=0) buffer out_buf {
    uvec4 data[];
};
void main() {
    uvec3 size = gl_WorkGroupSize;
    data[gl_GlobalInvocationID.x] = uvec4(size, k_items + gl_NumWorkGroups.x + gl_WorkGroupID.y + gl_LocalInvocationID.z);
}
@end

@program io vs fs
@program io_cs cs
