#version 450
#extension GL_GOOGLE_include_directive : require
#include "video_common.glsl"
layout(location = 0) out vec4 color;

// The palette's dither: a pixel above or below both neighbours of a pair by up to its step is averaged in.
float smooth_weight(vec3 c, vec3 n) {
    vec3 e = abs(n - c);
    return clamp((tune.y - max(e.r, max(e.g, e.b))) / (tune.y - tune.x), 0.0, 1.0);
}

void main() {
    const ivec2 pairs[4] = ivec2[4](ivec2(1, 0), ivec2(0, 1), ivec2(1, 1), ivec2(1, -1));
    ivec2 p = ivec2(gl_FragCoord.xy), last = ivec2(src.x - 1, src.y - 1);
    vec3 c = texelFetch(frame, p, 0).rgb, sum = c;
    float lc = luma(c), total = 1.0;
    for (int i = 0; i < 4; i++) {
        vec3 a = texelFetch(frame, clamp(p - pairs[i], ivec2(0), last), 0).rgb;
        vec3 b = texelFetch(frame, clamp(p + pairs[i], ivec2(0), last), 0).rgb;
        float da = luma(a) - lc, db = luma(b) - lc, k = i < 2 ? 1.0 / 6.0 : 0.25;
        bool extremum = da * db > 0.0;
        float wa = (extremum || abs(da) < 0.002) ? smooth_weight(c, a) * k : 0.0;
        float wb = (extremum || abs(db) < 0.002) ? smooth_weight(c, b) * k : 0.0;
        sum += a * wa + b * wb;
        total += wa + wb;
    }
    color = vec4(sum / total, 1.0);
}
