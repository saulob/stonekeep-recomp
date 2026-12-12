#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_common.glsl"
layout(set = 2, binding = 0) uniform sampler2D enhanced;
layout(location = 0) in vec2 px;
layout(location = 0) out vec4 color;

void main() {
    vec2 logical, u;
    if (!source_position(px, logical, u)) discard;
    float inset = 0.5 / enh.x;
    u = clamp(u, win.xy + inset, win.xy + win.zw - inset);
    vec4 c = textureLod(enhanced, u / enh.yz, 0.0);
    if (c.a <= 0.0) discard;
    color = vec4(clamp(c.rgb / c.a, 0.0, 1.0), clamp((c.a - 0.5) * 1.5 + 0.5, 0.0, 1.0));
}
