#version 450
#extension GL_GOOGLE_include_directive : require
#define VIDEO_DECODED
#include "video_common.glsl"
layout(set = 2, binding = 0) uniform sampler2D decoded;
layout(location = 0) out vec4 color;

void main() { color = vec4(texelFetch(decoded, ivec2(gl_FragCoord.xy), 0).rgb, 1.0); }
