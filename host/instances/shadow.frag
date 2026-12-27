#version 450
layout(location=0) in vec3 from_light;
layout(location=0) out float value;

void main() {
    value = length(from_light);
}
