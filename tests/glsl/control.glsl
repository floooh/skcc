// LLM maintained
// Coverage: control flow, functions, out/inout parameters, global initializers.
@fs fs
layout(location=0) in vec4 color;
layout(location=1) flat in int mode;
layout(location=0) out vec4 frag_color;

float g_scale = color.x * 2.0;
const float k_bias = sin(0.5);
int counter = 0;

int bump() {
    counter++;
    return counter;
}

void split(in vec4 v, out vec3 rgb, inout float a) {
    rgb = v.rgb;
    a *= v.a;
}

float sum_to(int n) {
    float s = 0.0;
    for (int i = 0; i < n; i++) {
        if (i == 3) {
            continue;
        }
        s += float(i);
        if (s > 100.0) {
            break;
        }
    }
    return s;
}

float early(float x) {
    if (x > 0.5) {
        return 1.0;
    } else {
        return 0.0;
    }
}

float loop_return(int n) {
    for (;;) {
        if (n > 4) {
            return float(n);
        }
        n++;
    }
}

void main() {
    vec3 rgb;
    float a = 0.5;
    split(color, rgb, a);
    float acc = 0.0;
    int i = 0;
    while (i < mode) {
        acc += 1.0;
        i++;
    }
    do {
        acc *= 0.5;
        i--;
    } while (i > 0 && bump() < 10);
    for (int k = 0; bool b = k < 3; k++) {
        acc += float(k);
    }
    switch (mode) {
        case 0:
            acc += 1.0;
        case 1:
            acc += 2.0;
            break;
        default:
            acc -= 1.0;
        case 5:
        case 6: {
            acc = -acc;
            break;
        }
        case 7:
            break;
    }
    switch (mode) {
    }
    float t = (mode > 2) ? acc : sum_to(mode);
    float u = (mode > 2 || bump() > 3) ? 1.0 : 0.0;
    float w = (acc > 0.0 && color.a > 0.5) ? early(acc) : loop_return(mode);
    if (color.a < 0.01) {
        discard;
    }
    i = (bump(), bump());
    frag_color = vec4(rgb * a * g_scale + k_bias, t + u + w + acc + float(i));
}
@end

@vs vs
layout(location=0) in vec4 pos;
layout(location=0) out vec4 color;
layout(location=1) flat out int mode;
void main() {
    gl_Position = pos;
    color = pos;
    mode = gl_VertexIndex % 8;
}
@end

@program control vs fs
