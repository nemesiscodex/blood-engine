#version 450
// Turn the distance in the resolved second output back into the depth of the projection, for
// sessions whose own depth buffer has several samples and cannot be read.
layout(set=2,binding=0) uniform sampler2D second;
layout(set=3,binding=0) uniform Settings { vec4 source; vec4 range; }; // Channel and linear, near and far.

void main() {
    float value = texelFetch(second, ivec2(gl_FragCoord.xy), 0)[int(source.x)];
    float inverse = max(value, 0.0);
    if (source.y > 0.0) inverse = value > 0.0 ? 1.0 / value : 0.0;
    float scale = range.y > 0.0 ? range.y / (range.y - range.x) : 1.0;
    gl_FragDepth = clamp(scale * (1.0 - range.x * inverse), 0.0, 1.0);
}
