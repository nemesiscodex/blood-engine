#version 450
// Second upscaling pass: sharpen at the target size.
#include "fsr1.glsl"
layout(location=0) out vec4 color;

void main() { color = vec4(rcas(ivec2(gl_FragCoord.xy)), 1); }
