#version 450
// shadow.vert for instances. Compile with -DSKINNED for skinned meshes.
#include "instance.glsl"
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
    gl_Position = vec4(vec4(position.xyz, 1) * instance_transform(), 1);
    code = tag.x + first.y + second.z + state[0].x + state[VEC4S - 1].w + 16.0 * face.x + instance_values().x;
}
