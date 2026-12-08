// LLM maintained
// Coverage: uniform, buffer and push constant blocks, memory layouts, shared memory.
@cs cs
layout(local_size_x=16, local_size_y=4) in;

struct item_t {
    vec3 pos;
    bool alive;
    bvec2 flags;
    mat2x3 rm;
};

layout(binding=0, std140) uniform params {
    bool enabled;
    bvec3 mask;
    vec3 offset;
    item_t proto;
    layout(row_major) mat3x2 xform;
    float weights[3];
    item_t protos[2];
} p;

layout(binding=1, std430) buffer items_buf {
    uint count;
    layout(row_major) mat2 m;
    item_t items[];
} buf;

layout(binding=2) readonly buffer lut_buf {
    float lut[];
};

layout(binding=3) buffer counters {
    int min_value;
    uint total;
} cnt[2];

layout(push_constant) uniform pc {
    int frame;
    vec2 scale;
} pcs;

shared vec4 tile[gl_WorkGroupSize.x * gl_WorkGroupSize.y];
shared uint tile_count;

void main() {
    uint i = gl_GlobalInvocationID.x;
    uint li = gl_LocalInvocationIndex;
    if (li == 0u) {
        tile_count = 0u;
    }
    barrier();
    item_t it = buf.items[i];
    if (p.enabled && p.mask.y && it.alive && all(it.flags)) {
        it.pos += p.offset + p.proto.pos * p.weights[1] + p.protos[1].rm[0];
        it.flags = not(p.proto.flags);
        it.rm = transpose(p.xform) * mat2(1.0);
    }
    it.alive = !it.alive;
    buf.items[i] = it;
    buf.items[i].flags.y = true;
    buf.items[i].rm[1].z = lut[i % uint(lut.length())] * buf.m[0][1];
    tile[li] = vec4(it.pos, float(buf.items.length()) * pcs.scale.x + float(pcs.frame));
    atomicAdd(tile_count, 1u);
    atomicMin(cnt[1].min_value, int(i));
    uint old = atomicCompSwap(cnt[0].total, 0u, 1u);
    atomicExchange(buf.count, old + atomicOr(cnt[0].total, 2u));
    memoryBarrierShared();
    groupMemoryBarrier();
    memoryBarrierBuffer();
    memoryBarrier();
    barrier();
}
@end

@program blocks cs
