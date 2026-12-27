#version 450
// Clip position, color and a second value, all as uploaded. With PLACED, instance.glsl moves
// the position and the instance's four numbers add to the color.
#ifdef PLACED
#include "instance.glsl"
#endif
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=2) in vec4 other;
layout(location=0) out vec4 shade;
layout(location=1) out vec4 extra;
#ifndef VARIANT
invariant gl_Position;
#endif

void main() {
#ifdef PLACED
    gl_Position = vec4(vec4(position.xyz, 1) * instance_transform(), 1);
    shade = color + instance_values();
#else
    gl_Position = position;
    shade = color;
#endif
    extra = other;
}
