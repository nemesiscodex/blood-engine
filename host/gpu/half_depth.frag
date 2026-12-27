#version 450
// Reduce the scene's depth to half its size. Neighbors take the farthest and the nearest of their
// four pixels in turn, so near every silhouette some texel holds each side of it.
layout(set=2,binding=0) uniform sampler2D scene_depth;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(scene_depth, 0);
    ivec2 last = size - 1;
    // The four pixels around the middle of this texel: 2 * at and its neighbors for even sides.
    ivec2 first = ivec2(gl_FragCoord.xy * vec2(size) / vec2((size + 1) / 2) - 0.5);
    vec4 depth = vec4(
        texelFetch(scene_depth, min(first, last), 0).r,
        texelFetch(scene_depth, min(first + ivec2(1, 0), last), 0).r,
        texelFetch(scene_depth, min(first + ivec2(0, 1), last), 0).r,
        texelFetch(scene_depth, min(first + ivec2(1, 1), last), 0).r);
    bool far = ((at.x + at.y) & 1) == 0;
    gl_FragDepth = far ? max(max(depth.x, depth.y), max(depth.z, depth.w))
                       : min(min(depth.x, depth.y), min(depth.z, depth.w));
}
