#version 450
// First upscaling pass: from the scene size to the target size.
#include "fsr1.glsl"
layout(location=0) out vec4 color;

void main() { color = vec4(easu(floor(gl_FragCoord.xy)), 1); }
