#version 450
layout(location = 0) in vec4 position_uv;
layout(location = 1) in vec4 color;
layout(location = 2) in uint page;
layout(set = 1, binding = 0) uniform Target { vec4 size; };
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
layout(location = 2) flat out float sheet;

void main() {
    vec2 xy = position_uv.xy / size.xy;
    gl_Position = vec4(2.0 * xy.x - 1.0, 1.0 - 2.0 * xy.y, 0.0, 1.0);
    uv = position_uv.zw;
    tint = color;
    sheet = float(page);
}
