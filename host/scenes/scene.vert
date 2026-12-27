#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec4 uv;
layout(location=2) in vec4 unused_first;
layout(location=3) in vec4 unused_second;
layout(location=0) out vec2 at;

void main() {
    gl_Position = position;
    at = uv.xy;
}
