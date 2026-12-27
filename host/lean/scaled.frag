#version 450
// Post for scaled scenes. data[0].x picks what to show, data[0].y multiplies it.
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
#ifdef PYRAMID
layout(set=2,binding=2) uniform sampler2D pyramid;
#endif
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    vec2 uv = gl_FragCoord.xy / data[1].xy;
    vec3 value = texture(first, uv).rgb;
    if (data[0].x > 0.5) value = texture(second, uv).rgb;
    // The sizes and the alpha that post sees, against data[1].zw, data[2].xy and data[2].zw.
    if (data[0].x > 1.5) {
        ivec2 third = ivec2(0);
#ifdef PYRAMID
        third = textureSize(pyramid, 0);
#endif
        value = vec3(textureSize(first, 0) == ivec2(data[1].zw), textureSize(second, 0) == ivec2(data[2].xy),
            third == ivec2(data[2].zw) && texture(first, uv).a == 1);
    }
    color = vec4(value * data[0].y, 1);
}
