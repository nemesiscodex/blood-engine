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
    for (int i = 0; i < 4; ++i) {
        ivec2 pixel = first + ivec2(i & 1, i >> 1);
        float here = 1.0 - texelFetch(scene_depth, min(pixel, size - 1), 0).r;
        if (settings.x > 0.0) {
            // A pixel that averages both sides of an edge lies between its neighbors. No surface is
            // there, so take the neighbor that this texel stands for.
            float least = here;
            float most = here;
            for (int k = 0; k < 9; ++k) {
                float there = 1.0 - texelFetch(scene_depth, clamp(pixel + ivec2(k % 3, k / 3) - 1, ivec2(0), size - 1), 0).r;
                least = min(least, there);
                most = max(most, there);
            }
            if (least < here * (1.0 - settings.y) && here < most * (1.0 - settings.y)) here = far ? least : most;
        }
        best = far ? min(best, here) : max(best, here);
    }
    gl_FragDepth = 1.0 - best;
}
