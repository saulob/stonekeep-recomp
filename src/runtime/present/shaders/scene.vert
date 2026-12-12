#version 450
// Port of the vs entry of scene_gpu_d3d11.c; SDL GPU flips Vulkan's viewport, so the D3D projection carries over.
layout(std140, set = 1, binding = 0) uniform Draw {
    vec4 quad;
    vec4 dest;
    vec4 win;
    ivec4 clip;
    vec4 scale;
    vec4 enh;
};
layout(location = 0) out vec2 px;

void main() {
    vec2 c = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    vec2 p = vec2(mix(quad.x, quad.z, c.x), mix(quad.y, quad.w, c.y));
    px = p;
    gl_Position = vec4(p.x / scale.x * 2.0 - 1.0, 1.0 - p.y / scale.y * 2.0, 0.0, 1.0);
}
