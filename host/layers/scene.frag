#version 450
layout(location=0) in vec3 at;
layout(set=2,binding=0) uniform sampler2DArray colors;
layout(set=2,binding=1) uniform sampler2DArray normals;
// Binding 2 belongs to the shadow atlas, so a third array is always binding 3.
layout(set=2,binding=3) uniform sampler2DArray heights;
layout(location=0) out vec4 color;

// Unpack 24 bits from three exact channels. Filtering would blend the packed bytes.
float height(vec2 uv, float layer) {
    ivec2 size = textureSize(heights, 0).xy;
    ivec2 texel = ivec2(fract(uv) * vec2(size));
    uvec3 bytes = uvec3(texelFetch(heights, ivec3(texel, int(layer + 0.5)), 0).rgb * 255.0 + 0.5);
    return float(bytes.r << 16 | bytes.g << 8 | bytes.b) / 16777215.0;
}

void main() {
    // BC5 and RGBA8 both store x and y in red and green. The length of one gives z.
    vec2 slope = texture(normals, at).rg * 2.0 - 1.0;
    vec3 normal = vec3(slope, sqrt(max(0.0, 1.0 - dot(slope, slope))));
    float light = 0.25 + 0.75 * max(0.0, dot(normal, normalize(vec3(-0.5, -0.6, 0.7))));
    // Contour lines show the packed heights.
    float steps = height(at.xy, at.z) * 8.0;
    float line = smoothstep(0.0, 0.12, abs(fract(steps) - 0.5));
    color = vec4(texture(colors, at).rgb * light * mix(0.35, 1.0, line), 1.0);
}
