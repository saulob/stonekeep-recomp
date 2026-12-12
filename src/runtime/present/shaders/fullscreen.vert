#version 450
// The fullscreen triangle of present_d3d.c and present_video.c (vs, vs_full); uv runs 0..2 across it.
layout(location = 0) out vec2 uv;

void main() {
    vec2 t = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    uv = t;
    gl_Position = vec4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);
}
