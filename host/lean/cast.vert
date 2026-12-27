#version 450
// Casters in clip space, a twentieth farther for each face. PLACED moves them by an instance.
#ifdef PLACED
#include "instance.glsl"
#endif
layout(location=0) in vec4 position;
layout(set=1,binding=0) uniform Params { vec4 data[8]; vec4 face; };

void main() {
#ifdef PLACED
    gl_Position = vec4(vec4(position.xyz, 1) * instance_transform(), 1);
#else
    gl_Position = position;
#endif
    gl_Position.z += face.x * 0.05;
}
