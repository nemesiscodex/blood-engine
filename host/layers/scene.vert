#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec4 uv; // xy across the tile, z the layer
layout(location=2) in vec4 unused_first;
layout(location=3) in vec4 unused_second;
layout(location=0) out vec3 at;

void main() {
    gl_Position = position;
    at = uv.xyz;
}
