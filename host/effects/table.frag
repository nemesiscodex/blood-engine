#version 450
// Sum 16 of 1024 colors, chosen per pixel. CONSTANT keeps them in the shader, else in table 1.
// Both variants show the same picture. The measuring command compares their cost.
#include "bindings.glsl"
layout(location=0) in vec3 world;
layout(location=1) in vec3 facing;
layout(location=2) in vec3 tint;
layout(set=3, binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;
layout(location=1) out vec4 second;

#ifdef CONSTANT
#define ROW(i) vec4(fract(float(i) * 0.618034), fract(float(i) * 0.414214), fract(float(i) * 0.732051), 1.0)
#define ROWS4(i) ROW(i), ROW(i + 1), ROW(i + 2), ROW(i + 3)
#define ROWS16(i) ROWS4(i), ROWS4(i + 4), ROWS4(i + 8), ROWS4(i + 12)
#define ROWS64(i) ROWS16(i), ROWS16(i + 16), ROWS16(i + 32), ROWS16(i + 48)
#define ROWS256(i) ROWS64(i), ROWS64(i + 64), ROWS64(i + 128), ROWS64(i + 192)
const vec4 colors[1024] = vec4[](ROWS256(0), ROWS256(256), ROWS256(512), ROWS256(768));
#else
layout(std430, set=TABLE_SET, binding=TABLE(1)) readonly buffer Colors { vec4 colors[]; };
#endif

void main() {
    uvec2 at = uvec2(gl_FragCoord.xy);
    uint index = at.x * 7u + at.y * 131u;
    vec4 sum = vec4(0);
    for (int i = 0; i < 16; ++i) {
        sum += colors[index & 1023u];
        index = index * 5u + 3u;
    }
    color = vec4(sum.rgb / 32.0, 1);
    second = vec4(0, 0, 0, gl_FragCoord.w);
}
