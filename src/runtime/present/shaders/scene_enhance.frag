#version 450
#extension GL_GOOGLE_include_directive : require
#define SCENE_INDEXED
#include "scene_common.glsl"
layout(location = 0) out vec4 color;

void main() {
    float scale_up = enh.x, stride = 1.0 / enh.x;
    vec2 u = gl_FragCoord.xy / scale_up;
    vec4 e = smooth_texel(u);
    if (e.a <= 0.0) {
        color = vec4(0.0);
        return;
    }
    vec4 nb = smooth_texel(u + vec2(0.0, -stride)), nd = smooth_texel(u + vec2(-stride, 0.0));
    vec4 nf = smooth_texel(u + vec2(stride, 0.0)), nh = smooth_texel(u + vec2(0.0, stride));
    vec3 b = nb.a > 0.0 ? nb.rgb : e.rgb, d = nd.a > 0.0 ? nd.rgb : e.rgb;
    vec3 f = nf.a > 0.0 ? nf.rgb : e.rgb, h = nh.a > 0.0 ? nh.rgb : e.rgb;
    vec3 mn = min(min(min(d, e.rgb), min(f, b)), h), mx = max(max(max(d, e.rgb), max(f, b)), h);
    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
    float w = amp.g * -(1.0 / mix(8.0, 5.0, enh.w));
    vec3 rgb = clamp(clamp((b * w + d * w + f * w + h * w + e.rgb) / (1.0 + 4.0 * w), 0.0, 1.0), mn, mx);
    color = vec4(rgb * e.a, e.a);
}
