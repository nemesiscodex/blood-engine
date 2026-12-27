#version 450
// Copy one stored texel to each pixel. data[6] holds the layer, the array and 1 to show alpha
// as gray. data[7].x is the mip level.
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(set=2,binding=0) uniform sampler2DArray first;
layout(set=2,binding=1) uniform sampler2DArray second;
#ifdef SHADOW
layout(set=2,binding=2) uniform sampler2D shadow;
#endif
#ifdef THIRD
layout(set=2,binding=3) uniform sampler2DArray third; // Same number with and without shadows.
#endif
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    ivec3 at = ivec3(ivec2(gl_FragCoord.xy), int(data[6].x));
    int level = int(data[7].x);
    vec4 texel = data[6].y < 0.5 ? texelFetch(first, at, level) : texelFetch(second, at, level);
#ifdef THIRD
    if (data[6].y > 1.5) texel = texelFetch(third, at, level);
#endif
#ifdef SHADOW
    // An atlas without casters is clear, so this keeps the texel only when slot 2 is right.
    texel *= textureLod(shadow, vec2(0.5), 0).r;
#endif
    color = data[6].z > 0.5 ? texel.aaaa : texel;
}
