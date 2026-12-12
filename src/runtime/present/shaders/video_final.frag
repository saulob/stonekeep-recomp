#version 450
#extension GL_GOOGLE_include_directive : require
#include "video_common.glsl"
layout(location = 0) out vec4 color;

// Catmull-Rom, kept inside the four nearest texels so edges get no halo.
vec3 catmull(vec2 s) {
    vec2 t = s - 0.5, f = floor(t), a = t - f;
    ivec2 b = ivec2(f), last = ivec2(src.x - 1, src.y - 1);
    vec2 w0 = ((-0.5 * a + 1.0) * a - 0.5) * a, w1 = (1.5 * a - 2.5) * a * a + 1.0;
    vec2 w2 = ((-1.5 * a + 2.0) * a + 0.5) * a, w3 = (0.5 * a - 0.5) * a * a;
    vec4 wx = vec4(w0.x, w1.x, w2.x, w3.x), wy = vec4(w0.y, w1.y, w2.y, w3.y);
    vec3 sum = vec3(0.0), lo = vec3(1e9), hi = vec3(-1e9);
    for (int j = 0; j < 4; j++) {
        vec3 row = vec3(0.0);
        for (int k = 0; k < 4; k++) {
            vec3 c = texelFetch(frame, clamp(b + ivec2(k - 1, j - 1), ivec2(0), last), 0).rgb;
            row += c * wx[k];
            if ((j == 1 || j == 2) && (k == 1 || k == 2)) {
                lo = min(lo, c);
                hi = max(hi, c);
            }
        }
        sum += row * wy[j];
    }
    return clamp(sum, lo, hi);
}

void main() {
    vec3 c = clamp(catmull((gl_FragCoord.xy - video.xy) * vec2(src.x, src.y) / video.zw), 0.0, 1.0);
    if (src.z == 1) {
        float l = dot(c, vec3(0.299, 0.587, 0.114));
        c = clamp(mix(vec3(l), c, 1.3), 0.0, 1.0);
        c = clamp((c - 0.5) * 1.08 + 0.5, 0.0, 1.0);
    }
    color = vec4(c, 1.0);
}
