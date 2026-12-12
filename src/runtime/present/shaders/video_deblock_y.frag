#version 450
#extension GL_GOOGLE_include_directive : require
#include "video_common.glsl"
#include "video_deblock.glsl"
layout(location = 0) out vec4 color;

void main() { color = deblock_along(ivec2(gl_FragCoord.xy), ivec2(0, 1)); }
