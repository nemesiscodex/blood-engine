#version 450
layout(location=0) in vec2 at;
layout(set=2,binding=0) uniform sampler2DArray pattern;
layout(set=2,binding=1) uniform sampler2DArray tint;
layout(location=0) out vec4 color;

void main() {
    color = texture(pattern, vec3(at, 0)) * texture(tint, vec3(at, 1));
}
