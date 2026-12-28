#version 450
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec2 uv;
layout(set=2,binding=0) uniform sampler2D picture;
layout(set=2,binding=1) uniform sampler2D second;
layout(set=3,binding=0) uniform Params { vec4 data[VEC4S]; };
layout(set=3,binding=1) uniform Own { vec4 own[8]; };
layout(location=0) out vec4 color;

void main() {
    // own[0].x moves the look down by rows, so half a row shows linear filtering.
    float covered = texture(second, uv).a;
    vec3 c = texture(picture, uv + vec2(0, own[0].x / 3.0)).rgb;
    c.g += covered * own[0].y + data[0].x * own[7].w;
#ifdef SWAPPED
    c = c.bgr;
#endif
    color = vec4(c, 1);
}
