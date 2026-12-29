#version 450
// A deliberately costly surface shader: layered noise, then sixteen shadow texels.
// HOLES and SKIPPED add code that no pixel of the scene reaches, because every vertex has an alpha of 1.
// FLAT leaves all the shading out.
layout(location=0) in vec4 shade;
layout(location=1) in vec4 extra;
#ifdef COMPARED
layout(set=2,binding=11) uniform sampler2DShadow atlas;
#else
layout(set=2,binding=2) uniform sampler2D atlas;
#endif
layout(location=0) out vec4 first;
layout(location=1) out vec4 second;

float noise(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.547); }

float smooth_noise(vec2 p) {
    vec2 cell = floor(p), f = fract(p);
    f = f * f * (3 - 2 * f);
    return mix(mix(noise(cell), noise(cell + vec2(1, 0)), f.x),
        mix(noise(cell + vec2(0, 1)), noise(cell + vec2(1, 1)), f.x), f.y);
}

#ifdef SKIPPED
// Twelve lamps, each with a place, a cone and noise of its own, written out one by one.
#define LAMP(n) { \
    vec3 way = vec3(sin(n * 1.7), cos(n * 2.3), 0.4 + n * 0.05) - at; \
    float far = length(way), cone = pow(max(way.z / far, 0), 3.0 + n); \
    light += vec3(0.9, 0.5 + 0.03 * n, 0.2) * cone * smooth_noise(at.xy * (3.0 + n) + color.xy) / (0.1 + far * far); }
vec3 lamps(vec3 at, vec3 color) {
    vec3 light = vec3(0);
    LAMP(0.0) LAMP(1.0) LAMP(2.0) LAMP(3.0) LAMP(4.0) LAMP(5.0)
    LAMP(6.0) LAMP(7.0) LAMP(8.0) LAMP(9.0) LAMP(10.0) LAMP(11.0)
    return light;
}
#endif

#ifdef FLAT
void main() {
    first = vec4(shade.rgb, 1);
    second = vec4(shade.gb, 0.5, 1);
}
#else
void main() {
#ifdef HOLES
    if (shade.a < 0) discard;
#endif
    float sum = 0;
    vec2 p = extra.xy * 6;
    for (int i = 0; i < 24; ++i) {
        sum += smooth_noise(p) / float(i + 1);
        p = mat2(1.6, 1.2, -1.2, 1.6) * p + 3.1;
    }
    vec2 texel = 1.0 / vec2(textureSize(atlas, 0));
    vec2 at = vec2(extra.x / 3, extra.y / 2) * 0.9 + 0.01;
    float lit = 0;
#ifdef COMPARED
    // Each of the four reads compares and blends 2x2 texels.
    for (int y = 0; y < 4; y += 2)
        for (int x = 0; x < 4; x += 2) lit += 4 * texture(atlas, vec3(at + vec2(x + 0.5, y + 0.5) * texel, extra.z));
#else
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) lit += step(extra.z, texture(atlas, at + vec2(x, y) * texel).r);
#endif
    vec3 color = shade.rgb * sum * (0.2 + lit / 8);
#ifdef SKIPPED
    if (shade.a > 2) color += lamps(extra.xyz, color);
#endif
    first = vec4(color, 1);
    second = vec4(shade.gb, sum * 0.2, 1);
}
#endif
