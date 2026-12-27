#version 450
// Write the premultiplied color of the vertices. Shade 1 tints it, to tell the shaders apart.
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(location=0) out vec4 first;
#ifdef POST
layout(location=1) out vec4 second;
#endif

void main() {
#ifdef TINT
    first = vec4(gains.rg, 0.5, gains.a);
#else
    first = gains;
#endif
#if defined(LINEAR)
    second = vec4(0, 0, 0, 1.0 / gl_FragCoord.w);
#elif defined(INVERSE)
    second = vec4(0, 0, 0, gl_FragCoord.w);
#elif defined(POST)
    second = vec4(0.25);
#endif
}
