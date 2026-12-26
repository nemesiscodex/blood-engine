#version 450
layout(location=0) in vec4 position;
layout(location=1) in vec4 uv;
layout(location=2) in vec4 first;
layout(location=3) in vec4 second;
layout(set=1,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 coords;
layout(location=1) out vec4 gains;

void main() {
    gl_Position = position;
    coords = uv;
    gains = vec4(first.xy, second.xy) * data[0];
}
