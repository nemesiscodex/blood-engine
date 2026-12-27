#version 450
// One source for all three vertex inputs. -DLIST reads the expanded list from Gpu.upload.
// gpu/instance.sh compiles the same file for rigid and skinned instances.
#ifndef LIST
#include "instance.glsl"
#endif
layout(location=0) in vec4 position;
layout(location=1) in vec4 normal;
layout(location=2) in vec4 color;
layout(location=3) in vec4 unused;
layout(set=1,binding=0) uniform Params { vec4 view[4]; vec4 light; vec4 rest[3]; };
layout(location=0) out vec3 world;
layout(location=1) out vec3 facing;
layout(location=2) out vec3 tint;

void main() {
#ifdef LIST
    world = position.xyz;
    facing = normal.xyz;
    tint = color.rgb;
#else
    mat3x4 m = instance_transform();
    world = vec4(position.xyz, 1) * m;
    facing = instance_normal(m, normal.xyz);
    tint = color.rgb * instance_values().rgb;
#endif
    vec4 p = vec4(world, 1);
    gl_Position = vec4(dot(view[0], p), dot(view[1], p), dot(view[2], p), dot(view[3], p));
}
