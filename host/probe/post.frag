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
    // Outer rows need clamp. Linear filtering would mix the middle row with the clear below.
    vec2 at = vec2(uv.x, uv.y * 2.0 - 5.0 / 12.0);
    // Read in reverse order to catch translators that renumber texture bindings.
    vec4 b = texture(second, at);
    vec4 a = texture(first, at);
    color = vec4(a.r * 0.25 + b.r, a.g + b.g * 0.25, a.b + b.b + b.a * data[VEC4S - 1].w, 1) * a.a;
#ifdef SWAPPED
    color = color.bgra;
#endif
}
