#version 450
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

// Expose one attachment reading per frame. Scene RGB is stored at twice its value.
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 a = texelFetch(first, at, 0);
    vec4 b = texelFetch(second, at, 0);
    vec3 value;
    switch (int(data[7].x)) {
        case 0: value = a.rgb * 0.5; break;
        case 1: value = a.aaa; break;
        case 2: value = b.rgb; break;
        default: value = b.aaa; break;
    }
    color = vec4(value, 1);
}
