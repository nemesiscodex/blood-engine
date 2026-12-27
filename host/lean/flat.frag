#version 450
// Copy both values to the outputs. POST adds the second one. HOLES leaves out every other pixel.
layout(location=0) in vec4 shade;
layout(location=1) in vec4 extra;
layout(location=0) out vec4 first;
#ifdef POST
layout(location=1) out vec4 second;
#endif

void main() {
#ifdef HOLES
    if (mod(gl_FragCoord.x + gl_FragCoord.y, 2.0) < 1.0) discard;
#endif
    first = shade;
#ifdef POST
    second = extra;
#endif
}
