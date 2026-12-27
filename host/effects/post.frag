#version 450
// Add the bloom and fit the scene into the range of the display.
#include "bindings.glsl"
layout(location=0) in vec2 uv;
layout(set=2, binding=0) uniform sampler2D scene;
layout(set=2, binding=EXTRA(1)) uniform sampler2D bloom;
layout(set=3, binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    vec3 light = texture(scene, uv).rgb;
    float strength = data[7].w;
    if (strength > 0.0) light += textureLod(bloom, uv, 0).rgb * strength;
    light *= 1.4;
    light = light * (2.51 * light + 0.03) / (light * (2.43 * light + 0.59) + 0.14);
    color = vec4(pow(clamp(light, 0.0, 1.0), vec3(1.0 / 2.2)), 1);
}
