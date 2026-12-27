#version 450
// One output pixel per shadow face. Red is (depth - data[0].x) * data[0].y, read plainly. Green
// is the hardware comparison with data[0].z. data[1].xy is the spot within the face, 0 to 1.
layout(set=2,binding=0) uniform sampler2DArray a;
layout(set=2,binding=2) uniform sampler2D atlas;
#ifdef THIRD
layout(set=2,binding=3) uniform sampler2DArray third;
#endif
layout(set=2,binding=11) uniform sampler2DShadow compared;
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    vec2 at = (floor(gl_FragCoord.xy) + data[1].xy) / vec2(3, 2);
    float lit = textureLod(compared, vec3(at, data[0].z), 0);
    float depth = textureLod(atlas, at, 0).r;
    color = vec4((depth - data[0].x) * data[0].y, lit, textureLod(a, vec3(0), 0).b, 1);
#ifdef THIRD
    color.b *= texelFetch(third, ivec3(0), 0).g;
#endif
}
