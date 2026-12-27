#version 450
// surface.vert for instances. Compile with -DSKINNED for skinned meshes.
#include "instance.glsl"
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec4 position;
layout(location=1) in vec4 uv;
layout(location=2) in vec4 first;
layout(location=3) in vec4 second;
layout(set=1,binding=0) uniform Params { vec4 data[VEC4S]; };
layout(location=0) out vec4 coords;
layout(location=1) out vec4 gains;
#ifdef INVARIANT
invariant gl_Position; // For Target.prepass.
#endif

void main() {
    gl_Position = vec4(vec4(position.xyz, 1) * instance_transform(), 1);
    coords = uv;
    gains = (vec4(first.xy, second.xy) + instance_values()) * (data[0] + data[VEC4S - 1].z);
}
