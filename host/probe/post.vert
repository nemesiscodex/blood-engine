#version 450
layout(location=0) out vec2 uv;

void main() {
    // Clockwise at the far plane to catch inherited backface culling or LESS.
    uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(uv.x * 2 - 1, 1 - uv.y * 2, 1, 1);
}
