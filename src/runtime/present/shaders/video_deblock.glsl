// An edge between two blocks is judged over its lines: a small step, larger than every change inside both blocks and
// never against black, is spread over them; real edges and busy blocks keep theirs.
float chmax(vec3 v) { return max(v.r, max(v.g, v.b)); }
float calm(vec3 a, vec3 b, vec3 c) { return max(chmax(abs(b - a)), chmax(abs(c - b))); }
int idot(ivec2 a, ivec2 b) { return a.x * b.x + a.y * b.y; }

vec3 block_step(ivec2 e, ivec2 d) {
    ivec2 along = d.yx, first = e - (idot(e, along) & (BLOCK - 1)) * along;
    float step_size = 0.0, inner = 0.0, darkest = 1.0;
    for (int k = 0; k < BLOCK; k++) {
        ivec2 l = first + k * along;
        vec3 p0 = px(l - d), p1 = px(l - 2 * d), p2 = px(l - 3 * d);
        vec3 q0 = px(l), q1 = px(l + d), q2 = px(l + 2 * d);
        step_size = max(step_size, chmax(abs(q0 - p0)));
        inner = max(inner, max(calm(p0, p1, p2), calm(q0, q1, q2)));
        darkest = min(darkest, min(chmax(p0), chmax(q0)));
    }
    if (darkest <= 0.0 || step_size <= inner) return vec3(0.0);
    float w = (1.0 - smoothstep(deblock.x, deblock.y, step_size)) * (1.0 - smoothstep(deblock.z, deblock.w, inner));
    return (px(e) - px(e - d)) * w;
}

vec4 deblock_along(ivec2 p, ivec2 d) {
    int i = idot(p, d) & (BLOCK - 1), n = idot(ivec2(src.x, src.y), d);
    ivec2 first = p - i * d;
    vec3 c = px(p);
    if (i < 2 && idot(first, d) > 0) c -= (i == 0 ? 0.375 : 0.125) * block_step(first, d);
    if (i >= BLOCK - 2 && idot(first, d) + BLOCK < n) c += (i == BLOCK - 1 ? 0.375 : 0.125) * block_step(first + BLOCK * d, d);
    return vec4(c, 1.0);
}
