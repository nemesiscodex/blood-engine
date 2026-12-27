#version 450
layout(location=0) in vec4 coords;
layout(location=1) in vec4 gains;
layout(set=2,binding=0) uniform sampler2DArray a;
layout(set=2,binding=1) uniform sampler2DArray b;
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    bool oneSided = gains.y > 0.5;
    if (oneSided && !gl_FrontFacing) discard;
    float r = textureLod(a, vec3(coords.xy, data[6].x), data[7].x).r;
    float g = textureLod(b, vec3(coords.zw, data[6].y), data[7].x).g;
    color = vec4(r * gains.x, g * gains.z, 0, 1);
}
