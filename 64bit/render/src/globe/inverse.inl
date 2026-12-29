// inverse.inl - from a point of the unit sphere to its place on the net, in shader form (CvGlobeNet.h's fromSphere()).
// Wants PI, EDGE and corner() before it.
// SPDX-License-Identifier: GPL-3.0-or-later
static const char kInverse[] = R"(
// p as a sum of the three corners
float3 parts(float3 p, float3 a, float3 b, float3 c) {
    const float d = dot(a, cross(b, c));
    return float3(dot(p, cross(b, c)), dot(p, cross(c, a)), dot(p, cross(a, b))) / d;
}
float least(float3 g) { return min(g.x, min(g.y, g.z)); }
// CvGlobeNet.h's fromSphere()
float2 latticeOf(float3 p, float N) {
    const float turn = atan2(p.y, p.x) * 5 / (2 * PI);
    const float up = p.z < 0 ? -1 : 1, half_ = p.z < 0 ? 0.5 : 0;
    const float k = floor(turn - half_) + half_;
    int face = p.z < 0 ? 3 : 0;
    float at = p.z < 0 ? k - 0.5 : k - 1;
    float3 g = parts(p, corner(k, up), corner(k + 1, up), float3(0, 0, up));
    if (least(g) < 0) {
        // the belt: of the two triangles over this tenth of a turn the one that holds it
        const float h = floor(turn * 2) * 0.5, s = frac(h) < 0.25 ? 1 : -1;       // h: a corner above (s 1) or below
        const float3 g1 = parts(p, corner(h, s), corner(h + 1, s), corner(h + 0.5, -s));
        const float3 g2 = parts(p, corner(h - 0.5, -s), corner(h + 0.5, -s), corner(h, s));
        const bool first = least(g1) > least(g2);
        g = first ? g1 : g2;
        face = first == (s > 0) ? 2 : 1;                                          // 2: two corners above
        at = s > 0 ? h - 1 : first ? h - 0.5 : h - 1.5;
    }
    g = max(g, 0);
    float s = min(EDGE / (g.x + g.y + g.z), 0.894427191 / max(g.x, max(g.y, g.z)));
    [unroll] for (int i = 0; i < 5; i++) {
        const float3 x = min(g * s, 0.99);
        const float3 a = asin(x), da = g / sqrt(1 - x * x);
        s -= (a.x + a.y + a.z - EDGE) / (da.x + da.y + da.z);
    }
    const float3 w = asin(min(g * s, 1)) / EDGE;
    if (face == 0) return float2(at + w.y, 2 + w.z) * N;
    if (face == 1) return float2(at + w.y, 1 + w.z) * N;
    if (face == 2) return float2(at + 1 - w.x, 2 - w.z) * N;
    return float2(at + w.y + w.z, 1 - w.z) * N;
}
)";
