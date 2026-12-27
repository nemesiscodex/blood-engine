#version 450
// Show 64 values of one table, one per pixel. With POST this is post.frag.
#include "bindings.glsl"
layout(std430,set=2,binding=TABLE(0)) readonly buffer Rows { vec4 rows[]; };
layout(std430,set=2,binding=TABLE(1)) readonly buffer Words { uint words[]; };
layout(std430,set=2,binding=TABLE(3)) readonly buffer More { uint more[]; };
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
#ifdef POST
layout(set=2,binding=0) uniform sampler2D scene;
#else
layout(set=2,binding=0) uniform sampler2DArray scene;
#endif
layout(location=0) out vec4 color;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    uint index = uint(data[6].y) + uint(at.y * 8 + at.x);
    uint word = data[6].x == 0 ? uint(rows[index / 4][index % 4]) : data[6].x == 1 ? words[index] : more[index];
#ifdef POST
    float used = texelFetch(scene, ivec2(0), 0).a; // Always 1.
#else
    float used = texelFetch(scene, ivec3(0), 0).g; // Always 1.
#endif
    color = vec4(uvec3(word >> 16, word >> 8, word) & 255u, 255) / 255.0 * used;
}
