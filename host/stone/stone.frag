#version 450
#include "world_surface.glsl"
layout(location=0) in vec3 world;
layout(location=1) in vec3 facing;
layout(location=2) in vec4 info;
layout(set=2,binding=0) uniform sampler2DArray detail;
layout(set=2,binding=1) uniform sampler2DArray relief;
layout(set=3,binding=0) uniform Params { vec4 view[4]; vec4 sun; vec4 dust; vec4 snow; vec4 water; };
layout(location=0) out vec4 color;

// Offscreen calibration. The upper strip repeats at a fixed world pitch.
// Below it the left half faces up and the right half faces sideways.
vec3 probe(vec3 n) {
    vec3 weights = ws_triplanar_weights(n,4);
    vec3 bumped = ws_triplanar_normal(relief,0,world,n,weights,2,1);
    float stripe = ws_triplanar_sample(detail,0,world,weights,2).r;
    if (world.y > 0.75) return vec3(stripe,bumped.x,bumped.z);
    vec3 up = sun.w == 2 ? vec3(0,0,1) : vec3(0,1,0);
    WsMaskParams p = WsMaskParams(dust,vec4(0.6,0.9,0.2,0.2),vec4(-0.6,0.2,0,1),vec4(0));
    WsMasks m = ws_surface_masks(world,world.x < 0 ? up : n,up,0.5,p);
    return vec3(m.moss,m.snow,m.wet);
}

void main() {
    vec3 sand = vec3(217,183,140)/255.0;
    vec3 n = normalize(facing);
    if (sun.w > 0) {
        color = vec4(probe(n),1);
    } else if (info.x == 1) {
        if (info.z < 0) discard;
        color = vec4(0.55,0.45,0.47,1);
    } else if (info.x == 2) {
        color = vec4(sand,1);
    } else if (info.x == 3) {
        color = vec4(vec3(0.91+0.09*max(0,dot(n,normalize(sun.xyz)))),1);
    } else if (info.x == 4) {
        vec2 q = vec2(info.z,abs(info.w));
        float arrow = min(max(q.y-0.045,abs(q.x+0.12)-0.3),max(0.07-q.x,q.y+0.68*q.x-0.3));
        if (arrow > 0.04) discard;
        color = vec4(vec3(arrow < 0 ? 1.0 : 0.12),1);
    } else {
        WsMaskParams p = WsMaskParams(dust,snow,vec4(0),vec4(1,0,4,water.w));
        WsMasks masks = ws_surface_masks(world,n,vec3(0,1,0),0.5,p);
        vec3 clay = mix(vec3(184,101,74)/255.0,sand,masks.moss*0.83);
        vec3 tint = ws_debug_copy_tint(info.y) * (mod(info.y,2)==0 ? 0.58 : 1.12);
        float sunlit = max(dot(n,normalize(sun.xyz)),0);
        vec3 light = vec3(0.59,0.53,0.61) + vec3(0.66,0.66,0.58)*sunlit + 0.11*n.y;
        color = vec4(mix(clay,tint,p.detail.w)*light,1);
    }
}
