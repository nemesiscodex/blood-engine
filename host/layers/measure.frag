#version 450
layout(location=0) in vec3 at;
layout(set=2,binding=0) uniform sampler2DArray first;
layout(set=2,binding=1) uniform sampler2DArray second;
layout(location=0) out vec4 color;

void main() {
    color = mix(texture(first, at), texture(second, at), 0.5);
}
