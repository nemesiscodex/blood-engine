#version 450
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec2 uv;
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
layout(set=3,binding=0) uniform Params { vec4 data[VEC4S]; };
layout(location=0) out vec4 color;

void main() {
    // Read in reverse order to catch translators that renumber texture bindings.
    float g = texture(second, uv).g * data[VEC4S - 1].w;
    float r = texture(first, uv).r;
    // Blue numbers the output pixels, so a wrong viewport or size changes every mip.
    color = vec4(r, g, gl_FragCoord.x + 4.0 * gl_FragCoord.y, 1);
}
