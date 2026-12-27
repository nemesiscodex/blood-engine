#version 450
// One sheet of fire, premultiplied, for full-size or half-size blending. It uses only what
// interpolates, never gl_FragCoord, so both sizes look alike.
#include "bindings.glsl"
layout(location=0) in vec3 world;
layout(location=1) in vec3 facing; // Across from -1 to 1, up from 0 to 1, and a seed.
layout(location=2) in vec3 tint;
layout(set=3, binding=0) uniform Params { vec4 data[8]; };
#include "fog.glsl"
layout(location=0) out vec4 color;
layout(location=1) out vec4 unused;

void main() {
    vec3 at = vec3(facing.x * 2.6, facing.y * 3.2 - TIME * 1.8, facing.z + TIME * 0.4);
    float turbulence = 0.0;
    float weight = 0.5;
    for (int i = 0; i < 5; ++i) {
        turbulence += weight * noise(at);
        at = at * 2.03 + 7.1;
        weight *= 0.5;
    }
    float side = abs(facing.x + (turbulence - 0.5) * 2.2 * facing.y) * (1.0 + 1.6 * facing.y);
    float body = smoothstep(0.8, 0.0, side) * smoothstep(1.0, 0.45, facing.y + turbulence * 0.4) * smoothstep(0.0, 0.08, facing.y);
    vec3 fire = mix(vec3(2.6, 0.55, 0.08), vec3(5.0, 2.6, 0.7), body * (1.0 - facing.y));
    color = vec4(fire * tint * body * 0.3, body * 0.35);
    unused = vec4(0);
}
