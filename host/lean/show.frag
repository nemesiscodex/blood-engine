#version 450
// Show one stored value: data[0].x picks the input, y is subtracted, z multiplies and
// w = 1 shows alpha as gray.
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 b = texelFetch(second, at, 0);
    vec4 a = texelFetch(first, at, 0);
    vec4 value = data[0].x < 0.5 ? a : b;
    color = vec4(((data[0].w > 0.5 ? value.aaa : value.rgb) - data[0].y) * data[0].z, 1);
}
