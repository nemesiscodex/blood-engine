#version 450
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec4 position;
layout(location=1) in vec4 tag;
layout(location=2) in vec4 first;
layout(location=3) in vec4 second;
layout(set=1,binding=0) uniform Params { vec4 state[VEC4S]; vec4 face; };
layout(location=0) flat out float code;

void main() {
    gl_Position = position;
    code = tag.x + first.y + second.z + state[0].x + state[VEC4S - 1].w + 16.0 * face.x;
    if (any(notEqual(face.yzw, vec3(0)))) code = 255.0;
}
