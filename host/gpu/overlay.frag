#version 450
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) flat in float sheet;
layout(set = 2, binding = 0) uniform sampler2DArray atlas;
layout(location = 0) out vec4 color;

void main() {
    color = texture(atlas, vec3(uv, sheet)) * tint;
}
