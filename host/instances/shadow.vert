#version 450
// Same three inputs as scene.vert. Declare only the attributes in use.
#ifndef LIST
#include "instance.glsl"
#endif
#include "faces.glsl"
layout(location=0) in vec4 position;
layout(set=1,binding=0) uniform Params { vec4 view[4]; vec4 light; vec4 rest[3]; vec4 face; };
layout(location=0) out vec3 from_light;

void main() {
#ifdef LIST
    vec3 world = position.xyz;
#else
    vec3 world = vec4(position.xyz, 1) * instance_transform();
#endif
    from_light = (world - light.xyz) / light.w;
    // A square 90 degree view from 1/500 of the light range out to all of it.
    vec3 local = from_light * FACES[int(face.x)];
    const float near = 0.002;
    gl_Position = vec4(local.xy, (local.z - near) / (1 - near), local.z);
}
