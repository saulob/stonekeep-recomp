// What the movie passes share; a port of present_video.c's HLSL, which stays the reference.
layout(std140, set = 3, binding = 0) uniform Video {
    ivec4 src;
    vec4 video;
    vec4 tune;
    vec4 deblock;
};
#define BLOCK 8

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

#ifndef VIDEO_DECODED
layout(set = 2, binding = 0) uniform sampler2D frame;

vec3 px(ivec2 p) { return texelFetch(frame, clamp(p, ivec2(0), ivec2(src.x - 1, src.y - 1)), 0).rgb; }
#endif
