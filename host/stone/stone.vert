#version 450
#ifndef LIST
#include "instance.glsl"
#endif
layout(location=0) in vec4 position;
layout(location=1) in vec4 normal;
layout(set=1,binding=0) uniform Params { vec4 view[4]; vec4 sun; vec4 rest[3]; };
layout(location=0) out vec3 world;
layout(location=1) out vec3 facing;
layout(location=2) out vec4 info;

vec4 project(vec3 p) {
    vec4 v = vec4(p,1);
    return vec4(dot(view[0],v),dot(view[1],v),dot(view[2],v),dot(view[3],v));
}

void main() {
#ifdef LIST
    world = position.xyz;
    facing = normal.xyz;
    info = vec4(0);
#else
    mat3x4 m = instance_transform();
    world = vec4(position.xyz,1) * m;
    facing = instance_normal(m,normal.xyz);
    info = instance_values();
    if (info.x == 1) {
        info.z = world.y;
        world -= sun.xyz * (world.y / sun.y);
        world.y = 0.002;
    }
    if (info.x == 4) {
        vec4 center = project(vec4(0,0,0,1)*m);
        vec4 tip = project(vec4(1,0,0,1)*m);
        vec2 aspect = vec2(16.0/9.0,1);
        vec2 d = normalize((tip.xy/tip.w-center.xy/center.w)*aspect);
        vec2 uv = position.xy;
        vec2 offset = (uv.x*d + uv.y*vec2(-d.y,d.x))*0.107;
        gl_Position = vec4(mix(center.xy/center.w,tip.xy/tip.w,0.43)+offset/aspect,0.01,1);
        info.zw = uv;
        return;
    }
#endif
    gl_Position = sun.w > 0 ? vec4(world.xy,0.5-world.z*0.25,1) : project(world);
}
