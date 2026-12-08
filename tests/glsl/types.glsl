// LLM maintained
// Coverage: types, constructors, conversions, operators, swizzles, indexing.
@vs vs
struct light_t {
    vec3 dir;
    float intensity[2];
    bool on;
};

layout(location=0) in vec4 pos;
layout(location=1) in ivec2 iattr;
layout(location=2) in uvec2 uattr;
layout(location=0) out vec4 v_color;
layout(location=1) flat out dvec2 v_d;

const light_t k_light = light_t(vec3(0.0, 1.0, 0.0), float[2](1.0, 0.5), true);
const float k_table[4] = float[](1.0, 2.0, 3.0, 4.0);

mat3 rotate_z(float a) {
    return mat3(cos(a), sin(a), 0.0, -sin(a), cos(a), 0.0, 0.0, 0.0, 1.0);
}

void main() {
    int idx = gl_VertexIndex & 3;
    float table[4] = k_table;
    table[idx] += 1.0;
    float t = k_table[idx] + table[3 - idx];
    light_t lights[2];
    lights[0] = k_light;
    lights[1] = light_t(normalize(pos.xyz), float[2](t, 2.0), false);
    lights[idx & 1].intensity[1] *= 2.0;
    bool same = (lights[0] == lights[1]) || (table != k_table);
    mat4 m4 = mat4(rotate_z(t));
    mat2x3 m23 = mat2x3(m4);
    mat3x2 m32 = transpose(m23);
    mat2 m2 = m32 * m23 + mat2(1.0) - 0.5 * mat2(vec4(1, 2, 3, 4)) / 2.0;
    m2 = -m2;
    m2[1] = vec2(iattr);
    m2[idx & 1].y += 1.0;
    m4[3].xyz = rotate_z(1.0)[idx % 3];
    vec4 v = vec4(m2[0], vec2(uattr)) + vec4(m2) * m4;
    v.zx = v.xz;
    v.w = float(same) + float(iattr.x / 3) + float(uattr.y % 5u) + float(-iattr.y >> 1) + float(uattr.x << 2u);
    ivec3 iv = ivec3(v.xyz) & ~ivec3(1) | ivec3(2) ^ ivec3(iattr, 7);
    uvec2 uv = uvec2(iv.xy) + uattr * 2u;
    bvec2 bv = bvec2(uv.x > 3u, iv.z != 0);
    v.xy += vec2(bv) + vec2(uv) + vec2(lessThan(iv.xy, ivec2(4)));
    double d = double(v.x) * 2.0lf + 1.0lf;
    dvec2 dv = dvec2(d, float(iattr.y)) * dmat2(1.0lf);
    int si = int(v.y);
    uint su = uint(v.z) + uint(si);
    v.x += float(si++) + float(--su) + float(bool(su));
    v_d = dv;
    float arr2[2][3] = float[2][3](float[3](1.0, 2.0, 3.0), float[3](v.x, v.y, v.z));
    v.y += arr2[idx & 1][idx % 3] + float(arr2.length()) + float(arr2[0].length()) + float(v.length());
    v_color = v * k_light.intensity[1] + vec4(k_light.dir, 0.0) + vec4(vec3(1.0).xy, vec2(2.0).yx);
    gl_Position = pos;
}
@end

@fs fs
layout(location=0) in vec4 v_color;
layout(location=1) flat in dvec2 v_d;
layout(location=0) out vec4 frag_color;
void main() {
    frag_color = v_color + vec4(v_d.x);
}
@end

@program types vs fs
