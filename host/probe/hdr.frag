#version 450
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(set=2,binding=0) uniform sampler2DArray a;
layout(set=2,binding=1) uniform sampler2DArray b;
layout(set=3,binding=0) uniform Params { vec4 data[VEC4S]; };
layout(location=0) out vec4 first;
layout(location=1) out vec4 second;

void main() {
    first = vec4(texture(a, vec3(coords.xy, 0)).r * gains.x, 0, 0, 1);
    second = vec4(0, texture(b, vec3(coords.zw, 1)).g * data[0].y, 0, 1);
}
