// LLM maintained
// Coverage: built-in functions (math, geometry, matrices, bits, packing, derivatives, interpolation).
@fs fs
layout(location=0) in vec4 v;
layout(location=1) centroid in vec2 vc;
layout(location=2) sample in vec3 vs;
layout(location=3) noperspective in float vn;
layout(location=4) flat in ivec2 vi;
layout(location=5) flat in uvec2 vu;
layout(location=0) out vec4 frag_color;

void main() {
    vec4 a = radians(v) + degrees(v) + sin(v) + cos(v) + tan(v) + asin(v) + acos(v) + atan(v) + atan(v, v.wzyx);
    a += sinh(v) + cosh(v) + tanh(v) + asinh(v) + acosh(v) + atanh(v);
    a += pow(v, v) + exp(v) + log(v) + exp2(v) + log2(v) + sqrt(v) + inversesqrt(v);
    a += abs(v) + sign(v) + floor(v) + trunc(v) + round(v) + roundEven(v) + ceil(v) + fract(v);
    a += mod(v, 2.0) + mod(v, v) + min(v, 1.0) + max(v, v) + clamp(v, 0.0, 1.0) + clamp(v, v, v);
    a += mix(v, v.wzyx, 0.5) + mix(v, v.wzyx, v) + mix(v, v.yxwz, bvec4(true, false, true, false));
    a += step(0.5, v) + step(v, v) + smoothstep(0.0, 1.0, v) + smoothstep(v, v, v) + fma(v, v, v);
    vec4 whole;
    a += modf(v, whole) + whole;
    ivec4 e;
    a += frexp(v, e) + ldexp(v, e);
    a.x += float(isnan(v.x)) + float(any(isinf(v)));
    ivec4 bits = floatBitsToInt(v);
    uvec4 ubits = floatBitsToUint(v);
    a += intBitsToFloat(bits) + uintBitsToFloat(ubits);
    a.x += float(packUnorm2x16(v.xy) + packSnorm2x16(v.xy) + packUnorm4x8(v) + packSnorm4x8(v) + packHalf2x16(v.xy));
    a.xy += unpackUnorm2x16(vu.x) + unpackSnorm2x16(vu.y) + unpackHalf2x16(vu.x);
    a += unpackUnorm4x8(vu.x) + unpackSnorm4x8(vu.y);
    double d = packDouble2x32(vu);
    uvec2 du = unpackDouble2x32(d);
    a.x += length(v) + distance(v, a) + dot(v, a) + dot(v.x, a.x) + float(du.x);
    a.xyz += cross(v.xyz, a.xyz) + normalize(v.xyz) + faceforward(v.xyz, a.xyz, v.zyx);
    a.xyz += reflect(v.xyz, a.xyz) + refract(v.xyz, a.xyz, 0.5);
    mat3 m = mat3(v.xyz, a.xyz, vs);
    mat3 mi = inverse(m) + matrixCompMult(m, m) + outerProduct(v.xyz, a.xyz);
    a.x += determinant(mi) + transpose(mi)[1].y;
    bvec4 lt = lessThan(v, a);
    lt = lessThanEqual(v, a) == lt ? greaterThan(v, a) : greaterThanEqual(v, a);
    lt = equal(lt, notEqual(ivec4(v), ivec4(a)));
    a.x += float(all(lt)) + float(any(not(lt))) + float(all(equal(v, a)));
    uvec2 carry;
    uvec2 sum = uaddCarry(vu, vu, carry);
    uvec2 borrow;
    uvec2 diff = usubBorrow(vu, vu, borrow);
    uvec2 hi;
    uvec2 lo;
    umulExtended(vu, vu, hi, lo);
    ivec2 ihi;
    ivec2 ilo;
    imulExtended(vi, vi, ihi, ilo);
    ivec2 f = bitfieldExtract(vi, 1, 3) + bitfieldInsert(vi, vi, 2, 4) + bitfieldReverse(vi) + bitCount(vu) + findLSB(vu) + findMSB(vi) + findMSB(vu);
    uvec2 uf = bitfieldExtract(vu, 1, 3) + bitfieldReverse(vu);
    a.xy += vec2(sum + carry + diff + borrow + hi + lo + uf) + vec2(ihi + ilo + f);
    a += dFdx(v) + dFdy(v) + fwidth(v) + dFdxFine(v) + dFdyFine(v) + fwidthFine(v) + dFdxCoarse(v) + dFdyCoarse(v) + fwidthCoarse(v);
    a.xy += interpolateAtCentroid(vc) + interpolateAtSample(vc, 1) + interpolateAtOffset(vc, vec2(0.1));
    a.xyz += interpolateAtCentroid(vs).zyx + interpolateAtSample(vs, gl_SampleID);
    a.x += interpolateAtOffset(vn, vec2(0.0)) + gl_FragCoord.x + float(gl_FrontFacing) + gl_PointCoord.y + gl_SamplePosition.x;
    a.x += float(gl_SampleMaskIn[0]) + float(gl_HelperInvocation);
    gl_SampleMask[0] = 1;
    frag_color = a;
}
@end

@vs vs
layout(location=0) in vec4 pos;
layout(location=0) out vec4 v;
layout(location=1) centroid out vec2 vc;
layout(location=2) sample out vec3 vs;
layout(location=3) noperspective out float vn;
layout(location=4) flat out ivec2 vi;
layout(location=5) flat out uvec2 vu;
void main() {
    v = pos;
    vc = pos.xy;
    vs = pos.xyz;
    vn = pos.w;
    vi = ivec2(gl_InstanceIndex);
    vu = uvec2(gl_VertexIndex);
    gl_Position = pos;
    gl_PointSize = 2.0;
}
@end

@program builtins vs fs
