#version 450
// Tone map the first output and tint it a little with the second. Any input size works.
layout(location=0) in vec2 uv;
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
layout(location=0) out vec4 color;

void main() {
    vec4 b = texture(second, uv);
    vec3 a = texture(first, uv).rgb;
    color = vec4(a / (1 + a) * (0.9 + 0.1 * b.rgb), 1);
}
