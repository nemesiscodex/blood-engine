#version 450
// Lay the half-size layer over the scene. Blend the four nearest texels, but only those that were
// tested against about the same distance as this pixel, so color stays on its side of an edge.
layout(set=2,binding=0) uniform sampler2D layer;
layout(set=2,binding=1) uniform sampler2D layer_depth;
layout(set=2,binding=2) uniform sampler2D scene_depth;
layout(set=3,binding=0) uniform Settings { vec4 settings; }; // x is the edge of Gpu.half_layer.
layout(location=0) out vec4 color;

void main() {
    ivec2 last = textureSize(layer, 0) - 1;
    // Exactly half for even sides. Odd ones round up, and the layer still spans the whole scene.
    vec2 at = gl_FragCoord.xy * vec2(textureSize(layer, 0)) / vec2(textureSize(scene_depth, 0)) - 0.5;
    ivec2 base = ivec2(floor(at));
    vec2 part = at - vec2(base);
    vec4 share = vec4((1.0 - part.x) * (1.0 - part.y), part.x * (1.0 - part.y), (1.0 - part.x) * part.y, part.x * part.y);
    // With perspective, 1 - depth shrinks in proportion to one over the distance.
    float here = 1.0 - texelFetch(scene_depth, ivec2(gl_FragCoord.xy), 0).r;
    vec4 sum = vec4(0.0);
    float total = 0.0;
    for (int i = 0; i < 4; ++i) {
        ivec2 texel = clamp(base + ivec2(i & 1, i >> 1), ivec2(0), last);
        float there = 1.0 - texelFetch(layer_depth, texel, 0).r;
        if (abs(here - there) > settings.x * max(here, there)) continue;
        sum += texelFetch(layer, texel, 0) * share[i];
        total += share[i];
    }
    if (total > 0.0) {
        color = sum / total;
        return;
    }
    // Steep ground or the end of a thin pole. Take the texel with the closest distance around it.
    ivec2 closest = clamp(base, ivec2(0), last);
    float least = 2.0;
    for (int i = 0; i < 16; ++i) {
        ivec2 texel = clamp(base + ivec2(i & 3, i >> 2) - 1, ivec2(0), last);
        float apart = abs(here - 1.0 + texelFetch(layer_depth, texel, 0).r);
        if (apart >= least) continue;
        least = apart;
        closest = texel;
    }
    color = texelFetch(layer, closest, 0);
}
