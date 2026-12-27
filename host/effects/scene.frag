#version 450
// Lit solids in fog. FOG 0 leaves it out, 1 reads the sum from the compute passes with one lookup
// and 2 marches through the same fog for every pixel, to compare picture and cost.
#include "bindings.glsl"
layout(location=0) in vec3 world;
layout(location=1) in vec3 facing;
layout(location=2) in vec3 tint;
layout(set=2, binding=EXTRA(0)) uniform sampler3D fog_sums;
layout(set=3, binding=0) uniform Params { vec4 data[8]; };
#include "fog.glsl"
layout(location=0) out vec4 color;
layout(location=1) out vec4 second;

void main() {
    vec3 normal = normalize(facing);
    vec3 light = vec3(0.03, 0.04, 0.06) * (1.0 + normal.y);
    for (int i = 0; i < 2; ++i) {
        vec3 to = lights[2 * i].xyz - world;
        light += lights[2 * i + 1].rgb * max(0.0, dot(normal, normalize(to))) / (lights[2 * i].w + dot(to, to));
    }
    vec3 shade = tint * light;
    vec2 uv = gl_FragCoord.xy / PICTURE;
    float far = dot(world - CAMERA, FORWARD);
#if FOG == 1
    // A cell holds the sum at its far side, half a cell behind its middle.
    vec4 sum = textureLod(fog_sums, vec3(uv, slice_at(far) - 0.5 / float(SLICES)), 0);
    shade = shade * sum.a + sum.rgb;
#elif FOG == 2
    vec4 sum = vec4(0, 0, 0, 1);
    vec3 direction = ray(uv);
    float slant = length(direction);
    float from = 0.0;
    for (int z = 0; z < SLICES && from < far; ++z) {
        float to = min(far, distance_at(float(z + 1) / float(SLICES)));
        float middle = distance_at((float(z) + 0.5) / float(SLICES));
        sum = behind(sum, fog(CAMERA + direction * middle), (to - from) * slant);
        from = to;
    }
    shade = shade * sum.a + sum.rgb;
#endif
    color = vec4(shade, 1);
    second = vec4(0, 0, 0, gl_FragCoord.w); // One over the distance, for Gpu.depth_source.
}
