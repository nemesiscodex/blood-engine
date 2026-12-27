#version 450
// Set POST to 1 for a session with two outputs.
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(location=0) out vec4 first;
#if POST
layout(location=1) out vec4 second;
#endif

void main() {
    first = gains;
#if POST
    second = coords;
#endif
}
