#version 450
// Clip position, color and a second value, all as uploaded.
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=2) in vec4 other;
layout(location=0) out vec4 shade;
layout(location=1) out vec4 extra;

void main() {
    gl_Position = position;
    shade = color;
    extra = other;
}
