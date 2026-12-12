#version 450
#extension GL_GOOGLE_include_directive : require
#define SCENE_INDEXED
#include "scene_common.glsl"
layout(location = 0) in vec2 px;
layout(location = 0) out vec4 color;

void main() {
    vec2 logical, u;
    if (!source_position(px, logical, u)) discard;
    vec2 grow = scale.xy / vec2(320.0, 200.0) * dest.zw / win.zw;
    vec4 c;
    if (scale.z < 0.5) c = texel(ivec2(floor(u)));
    else if (scale.z < 1.5) c = min(grow.x, grow.y) >= 1.5 ? smooth_texel(u) : bilinear_texel(u, vec2(1.0));
    else if (scale.z < 2.5) c = bilinear_texel(u, grow);
    else c = bilinear_texel(u, vec2(1.0));
    if (c.a <= 0.0) discard;
    color = c;
}
