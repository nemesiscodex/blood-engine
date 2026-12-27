#version 450
// Copy both values to the two outputs of a session with post.
layout(location=0) in vec4 shade;
layout(location=1) in vec4 extra;
layout(location=0) out vec4 first;
layout(location=1) out vec4 second;

void main() {
    first = shade;
    second = extra;
}
