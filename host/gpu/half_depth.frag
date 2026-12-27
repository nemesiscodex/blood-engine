#version 450
// Reduce the scene's depth to half its size. Neighbors take the farthest and the nearest of their
// four pixels in turn, so near every silhouette some texel holds each side of it.
layout(set=2,binding=0) uniform sampler2D scene_depth;
layout(set=3,binding=0) uniform Settings { vec4 settings; }; // 1 when pixels average samples, then the edge.

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(scene_depth, 0);
    // The four pixels around the middle of this texel: 2 * at and its neighbors for even sides.
    ivec2 first = ivec2(gl_FragCoord.xy * vec2(size) / vec2((size + 1) / 2) - 0.5);
    bool far = ((at.x + at.y) & 1) == 0;
    float best = far ? 2.0 : -1.0; // Nearness, 1 - depth.
    if (settings.x == 0.0) {
        for (int i = 0; i < 4; ++i) {
            float here = 1.0 - texelFetch(scene_depth, min(first + ivec2(i & 1, i >> 1), size - 1), 0).r;
            best = far ? min(best, here) : max(best, here);
        }
        gl_FragDepth = 1.0 - best;
        return;
    }
    // A pixel that averages both sides of an edge lies between its neighbors. No surface is there,
    // so take the neighbor that this texel stands for. Read the four pixels and all around them.
    float block[16];
    for (int i = 0; i < 16; ++i)
        block[i] = 1.0 - texelFetch(scene_depth, clamp(first + ivec2(i & 3, i >> 2) - 1, ivec2(0), size - 1), 0).r;
    for (int i = 0; i < 4; ++i) {
        int middle = 5 + (i & 1) + 4 * (i >> 1);
        float here = block[middle];
        float least = here;
        float most = here;
        for (int y = -4; y <= 4; y += 4)
            for (int x = -1; x <= 1; ++x) {
                least = min(least, block[middle + x + y]);
                most = max(most, block[middle + x + y]);
            }
        if (least < here * (1.0 - settings.y) && here < most * (1.0 - settings.y)) here = far ? least : most;
        best = far ? min(best, here) : max(best, here);
    }
    gl_FragDepth = 1.0 - best;
}
