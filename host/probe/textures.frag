#version 450
// Show one texel per pixel of any extra texture, or one filtered sample of a 2D one.
// With POST this reads the scene as well, as post.frag.
#include "bindings.glsl"
layout(set=2,binding=EXTRA(0)) uniform sampler2D t0;
layout(set=2,binding=EXTRA(1)) uniform sampler2DArray t1;
layout(set=2,binding=EXTRA(2)) uniform sampler3D t2;
layout(set=2,binding=EXTRA(3)) uniform samplerCube t3;
layout(set=2,binding=EXTRA(4)) uniform sampler2D t4;
layout(set=2,binding=EXTRA(5)) uniform sampler2D t5;
layout(set=2,binding=EXTRA(6)) uniform sampler2DArray t6;
#ifdef COMPARED
layout(set=2,binding=SHADOW_COMPARE) uniform sampler2DShadow compared;
#else
layout(set=2,binding=EXTRA(7)) uniform sampler2D t7;
#endif
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
#ifdef POST
layout(set=2,binding=0) uniform sampler2D scene;
layout(set=2,binding=1) uniform sampler2D second;
#else
layout(set=2,binding=0) uniform sampler2DArray a;
layout(set=2,binding=1) uniform sampler2DArray b;
#ifdef SHADOW
layout(set=2,binding=2) uniform sampler2D shadow;
#endif
#ifdef THIRD
layout(set=2,binding=3) uniform sampler2DArray c;
#endif
#ifdef HDR
layout(location=1) out vec4 auxiliary;
#endif
#endif
layout(location=0) out vec4 color;

const vec3 faces[6] = vec3[](vec3(1,0,0), vec3(-1,0,0), vec3(0,1,0), vec3(0,-1,0), vec3(0,0,1), vec3(0,0,-1));

vec4 texel(int which, ivec2 at, int layer, int level) {
    if (which == 0) return texelFetch(t0, at, level);
    if (which == 1) return texelFetch(t1, ivec3(at, layer), level);
    if (which == 2) return texelFetch(t2, ivec3(at, layer), level);
    if (which == 3) return textureLod(t3, faces[layer], level);
    if (which == 4) return texelFetch(t4, at, level);
    if (which == 5) return texelFetch(t5, at, level);
    if (which == 6) return texelFetch(t6, ivec3(at, layer), level);
#ifdef COMPARED
    return vec4(0);
#else
    return texelFetch(t7, at, level);
#endif
}

vec4 filtered(int which, vec2 at) {
    if (which == 0) return textureLod(t0, at, 0);
    if (which == 4) return textureLod(t4, at, 0);
    if (which == 5) return textureLod(t5, at, 0);
#ifdef COMPARED
    return vec4(0);
#else
    return textureLod(t7, at, 0);
#endif
}

void main() {
    vec4 pick = data[6]; // Texture, layer, level and color scale.
    color = data[7].x > 0 ? filtered(int(pick.x), data[7].yz)
                          : texel(int(pick.x), ivec2(gl_FragCoord.xy), int(pick.y), int(pick.z));
    color = vec4(color.rgb * pick.w, 1);
#ifdef POST
    color = vec4(texture(scene, vec2(0.5)).rgb * 0.5 + texture(second, vec2(0.5)).rgb + color.rgb * 0.5, 1);
#else
    // The session's own arrays must still sit in their slots.
    color.b += texelFetch(a, ivec3(0), 0).r * texelFetch(b, ivec3(0), 0).g;
#ifdef SHADOW
    color.b *= texelFetch(shadow, ivec2(0), 0).r;
#endif
#ifdef COMPARED
    color.b *= textureLod(compared, vec3(0.1, 0.1, 0.5), 0); // Nothing casts, so everything is lit.
#endif
#ifdef THIRD
    color.b *= texelFetch(c, ivec3(0), 0).b;
#endif
#ifdef HDR
    auxiliary = vec4(0);
#endif
#endif
}
