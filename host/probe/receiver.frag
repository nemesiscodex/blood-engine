#version 450
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(set=2,binding=0) uniform sampler2DArray a;
layout(set=2,binding=1) uniform sampler2DArray b;
layout(set=2,binding=2) uniform sampler2D atlas;
layout(set=3,binding=0) uniform Params { vec4 data[VEC4S]; };
layout(location=0) out vec4 color;

void main() {
    // One output pixel per face. Sample near seams to detect linear filtering,
    // and outside the left edge to distinguish clamp from repeat.
    vec2 tile = floor(gl_FragCoord.xy);
    vec2 uv = (tile + 0.0625) / vec2(3, 2);
    if (tile.x == 0.0) uv.x = -0.125;
    float code = (1.0 - texture(atlas, uv).r) * 65536.0;
    float green = texture(a, vec3(coords.xy, 0)).g * gains.x;
    float blue = texture(b, vec3(coords.zw, 1)).b;
    if (textureSize(atlas, 0) != ivec2(3, 2) * int(data[VEC4S - 1].y)) blue = 0.0;
    color = vec4(code / 255.0, green, blue, 1);
}
