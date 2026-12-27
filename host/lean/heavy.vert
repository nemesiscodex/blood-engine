#version 450
// The measured scene. Positions arrive in clip space. With SHADOW each face looks along another axis.
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=2) in vec4 other;
#ifdef SHADOW
layout(set=1,binding=0) uniform Params { vec4 data[8]; vec4 face; };
#endif
layout(location=0) out vec4 shade;
layout(location=1) out vec4 extra;
invariant gl_Position;

void main() {
#ifdef SHADOW
    vec3 p = vec3(position.xy, position.z * 2 - 1);
    int axis = int(face.x);
    p = axis % 3 == 0 ? p.yzx : axis % 3 == 1 ? p.zxy : p.xyz;
    if (axis > 2) p.z = -p.z;
    gl_Position = vec4(p.xy, p.z * 0.5 + 0.5, 1);
#else
    gl_Position = position;
#endif
    shade = color;
    extra = other;
}
