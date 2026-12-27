#version 450
// Copy the first output at its own scale.
layout(location=0) in vec2 uv;
layout(set=2,binding=0) uniform sampler2D first;
layout(location=0) out vec4 color;

void main() { color = texture(first, uv); }
