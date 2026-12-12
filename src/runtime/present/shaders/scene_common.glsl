// What the scene's fragment shaders share; a port of the HLSL in scene_gpu_d3d11.c, which stays the reference.
layout(std140, set = 3, binding = 0) uniform Draw {
    vec4 quad;
    vec4 dest;
    vec4 win;
    ivec4 clip;
    vec4 scale;
    vec4 enh;
};

#ifdef SCENE_INDEXED
layout(set = 2, binding = 0) uniform usampler2D indices;
layout(set = 2, binding = 1) uniform usampler2D shade;
layout(set = 2, binding = 2) uniform sampler2D palette;

vec4 texel(ivec2 t) {
    t = clamp(t, ivec2(win.xy), ivec2(win.xy + win.zw) - 1);
    uint v = texelFetch(indices, t, 0).r;
    uint lit = texelFetch(shade, ivec2(int(v & 255u), 0), 0).r;
    return vec4(texelFetch(palette, ivec2(int(lit), 0), 0).rgb, float((v >> 8) & 1u));
}

vec4 bilinear_texel(vec2 u, vec2 grow) {
    vec2 q = u - 0.5, f = fract(q);
    ivec2 b = ivec2(floor(q));
    f = clamp((f - 0.5) * max(grow, vec2(1.0)) + 0.5, 0.0, 1.0);
    vec4 a = texel(b), bb = texel(b + ivec2(1, 0)), cc = texel(b + ivec2(0, 1)), d = texel(b + ivec2(1, 1));
    vec4 w = vec4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    vec4 cover = w * vec4(a.a, bb.a, cc.a, d.a);
    float total = cover.x + cover.y + cover.z + cover.w;
    vec3 rgb = (a.rgb * cover.x + bb.rgb * cover.y + cc.rgb * cover.z + d.rgb * cover.w) / max(total, 1e-5);
    return vec4(rgb, total);
}

vec4 smooth_texel(vec2 u) {
    vec2 t = u - 0.5, a = fract(t);
    ivec2 b = ivec2(floor(t));
    vec2 w0 = ((-0.5 * a + 1.0) * a - 0.5) * a, w1 = (1.5 * a - 2.5) * a * a + 1.0;
    vec2 w2 = ((-1.5 * a + 2.0) * a + 0.5) * a, w3 = (0.5 * a - 0.5) * a * a;
    vec4 wx = vec4(w0.x, w1.x, w2.x, w3.x), wy = vec4(w0.y, w1.y, w2.y, w3.y);
    vec4 bw = vec4((1.0 - a.x) * (1.0 - a.y), a.x * (1.0 - a.y), (1.0 - a.x) * a.y, a.x * a.y);
    vec3 sum = vec3(0.0), lo = vec3(1e9), hi = vec3(-1e9), bsum = vec3(0.0);
    float weight = 0.0, cover = 0.0;
    for (int j = 0; j < 4; j++) {
        for (int k = 0; k < 4; k++) {
            vec4 c = texel(b + ivec2(k - 1, j - 1));
            float w = wx[k] * wy[j] * c.a;
            sum += c.rgb * w;
            weight += w;
            if ((j == 1 || j == 2) && (k == 1 || k == 2)) {
                float bl = bw[(j - 1) * 2 + (k - 1)] * c.a;
                bsum += c.rgb * bl;
                cover += bl;
                if (c.a > 0.0) {
                    lo = min(lo, c.rgb);
                    hi = max(hi, c.rgb);
                }
            }
        }
    }
    vec3 edge = bsum / max(cover, 1e-5);
    vec3 rgb = weight > 0.5 ? clamp(sum / weight, lo, hi) : edge;
    return vec4(rgb, cover);
}
#endif

// The sprite's source position for this fragment, or false where the fragment is clipped away.
bool source_position(vec2 px, out vec2 logical, out vec2 u) {
    logical = px * vec2(320.0, 200.0) / scale.xy;
    ivec2 cell = ivec2(floor(logical));
    if (cell.x < clip.x || cell.y < clip.y || cell.x >= clip.z || cell.y >= clip.w) return false;
    u = (logical - dest.xy) / dest.zw * win.zw;
    if (scale.w > 0.5) u.x = win.z - u.x;
    u += win.xy;
    if (enh.w > 0.5 && (any(lessThan(u, win.xy)) || any(greaterThanEqual(u, win.xy + win.zw)))) return false;
    return true;
}
