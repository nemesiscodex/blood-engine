#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec4 detail; // Normal of a solid, or -1 to 1, 0 to 1 and a seed in a flame.
layout(location=2) in vec4 color;
layout(location=3) in vec4 unused;
layout(set=1, binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec3 world;
layout(location=1) out vec3 facing;
layout(location=2) out vec3 tint;

void main() {
    vec4 p = vec4(position.xyz, 1);
    gl_Position = vec4(dot(data[0], p), dot(data[1], p), dot(data[2], p), dot(data[3], p));
    world = position.xyz;
    facing = detail.xyz;
    tint = color.rgb;
}
