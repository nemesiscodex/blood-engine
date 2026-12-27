#version 450
#ifndef VEC4S
#define VEC4S 8 // Must equal Target.uniform_vec4s.
#endif
layout(location=0) in vec2 uv;
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
layout(set=2,binding=2) uniform sampler2D half_size;
layout(set=3,binding=0) uniform Params { vec4 data[VEC4S]; };
layout(location=0) out vec4 color;

void main() {
    // Each output column takes one reading. A 7x3 frame has 4x2, 2x1 and 1x1 levels.
    vec3 value;
    switch (int(gl_FragCoord.x)) {
        case 0: value = textureLod(half_size, vec2(0.125, uv.y), 0.0).rgb; break; // First texel.
        case 1: value = textureLod(half_size, vec2(0.5, uv.y), 0.0).rgb; break; // Between texels.
        case 2: value = textureLod(half_size, vec2(0.25, uv.y), 1.0).rgb; break;
        case 3: value = textureLod(half_size, vec2(0.5, uv.y), 2.0).rgb; break;
        case 4: value = textureLod(half_size, vec2(0.25, uv.y), 1.5).rgb; break; // Between levels.
        case 5: value = textureLod(half_size, vec2(-0.125, uv.y), 0.0).rgb; break; // Clamp, not repeat.
        default:
            // The full-size inputs keep slots 0 and 1.
            bool sized = textureSize(half_size, 0) == ivec2(4, 2) && textureQueryLevels(half_size) == 3
                && textureSize(first, 0) == ivec2(7, 3);
            value = vec3(texture(first, vec2(0.0, uv.y)).r, texture(second, vec2(0.0, uv.y)).g,
                sized ? data[VEC4S - 1].x : 0.0);
    }
    // Bring values up to 15.9 into the RGBA8 range.
    color = vec4(value * (16.0 / 255.0), 1);
}
