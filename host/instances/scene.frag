#version 450
#include "faces.glsl"
layout(location=0) in vec3 world;
layout(location=1) in vec3 facing;
layout(location=2) in vec3 tint;
layout(set=2,binding=2) uniform sampler2D atlas;
layout(set=3,binding=0) uniform Params { vec4 view[4]; vec4 light; vec4 rest[3]; };
layout(location=0) out vec4 color;

float lit(vec3 from_light) {
    vec3 a = abs(from_light);
    int face = a.x >= a.y && a.x >= a.z ? (from_light.x > 0 ? 0 : 1)
             : a.y >= a.z ? (from_light.y > 0 ? 2 : 3) : (from_light.z > 0 ? 4 : 5);
    vec3 local = from_light * FACES[face];
    vec2 uv = vec2(0.5, 0.5) + vec2(0.5, -0.5) * local.xy / local.z;
    // Stay inside the tile so the nearest sample never reads its neighbor.
    float edge = 1.5 / float(textureSize(atlas, 0).y);
    uv = (clamp(uv, edge, 1 - edge) + vec2(face % 3, face / 3)) / vec2(3, 2);
    return texture(atlas, uv).r * light.w + 0.15 < length(from_light) ? 0.0 : 1.0;
}

void main() {
    vec3 to_light = light.xyz - world;
    float reach = max(0.0, 1 - length(to_light) / light.w);
    vec3 n = normalize(facing);
    float sun = 0.35 + 0.35 * max(0.0, dot(n, normalize(vec3(0.3, 1, 0.4))));
    float lamp = 1.6 * reach * max(0.0, dot(n, normalize(to_light))) * lit(-to_light);
    color = vec4(tint * (sun + lamp), 1);
}
