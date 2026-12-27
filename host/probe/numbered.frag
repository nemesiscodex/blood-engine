#version 450
// One source for surface.frag, surface_1.frag and surface_2.frag. Each writes its own color.
#ifndef SHADE
#define SHADE 0
#endif
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(set=2,binding=0) uniform sampler2DArray a;
layout(set=2,binding=1) uniform sampler2DArray b;
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    float used = textureLod(a, coords.xyz, 0).r * textureLod(b, coords.xyz, 0).r * data[0].x;
    if (SHADE == 2 && gl_FragCoord.x < 1) discard;
    color = vec4(SHADE == 0, SHADE == 1, SHADE == 2, 1) * used;
}
