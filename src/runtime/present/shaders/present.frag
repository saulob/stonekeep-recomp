#version 450
// Port of present_d3d.c's k_hlsl (Theme Park's shader): sharp-bilinear, bilinear or point, then the vivid look.
layout(set = 2, binding = 0) uniform sampler2D picture_linear;
layout(set = 2, binding = 1) uniform sampler2D picture_point;
layout(std140, set = 3, binding = 0) uniform C {
    vec2 src;
    vec2 dst;
    int mode;
    int look;
    ivec2 pad;
};
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;

vec3 sharp(vec2 at) {
    vec2 scale = max(dst / src, vec2(1.0));
    vec2 texel = at * src, fl = floor(texel), c = fract(texel) - 0.5;
    vec2 range = 0.5 - 0.5 / scale;
    vec2 f = (c - clamp(c, -range, range)) * scale + 0.5;
    return texture(picture_linear, (fl + f) / src).rgb;
}

void main() {
    vec3 c;
    if (mode == 0) c = sharp(uv);
    else if (mode == 1) c = texture(picture_linear, uv).rgb;
    else c = texture(picture_point, uv).rgb;
    if (look == 1) {
        float l = dot(c, vec3(0.299, 0.587, 0.114));
        c = mix(vec3(l), c, 1.3);
        c = clamp((c - 0.5) * 1.08 + 0.5, 0.0, 1.0);
    }
    color = vec4(clamp(c, 0.0, 1.0), 1.0);
}
