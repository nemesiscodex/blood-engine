#version 450
// Show one texel per pixel of a texture that compute passes wrote, as surface.frag or post.frag.
#include "bindings.glsl"
layout(set=2,binding=EXTRA(0)) uniform sampler3D cells;
layout(set=2,binding=EXTRA(1)) uniform sampler3D sums;
layout(set=2,binding=EXTRA(2)) uniform sampler2D small;
layout(set=2,binding=EXTRA(3)) uniform sampler2D other;
layout(set=3,binding=0) uniform Params { vec4 data[8]; };
layout(location=0) out vec4 color;

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec4 pick = data[6]; // Texture, slice or level, alpha instead of blue.
    if (pick.x == 0) color = texelFetch(cells, ivec3(at, int(pick.y)), 0);
    else if (pick.x == 1) color = texelFetch(sums, ivec3(at, int(pick.y)), 0);
    else if (pick.x == 2) color = texelFetch(small, at, int(pick.y));
    else if (pick.x == 3) color = texelFetch(other, at, int(pick.y));
    else color = vec4(51.0 / 255.0, 0, 0, 1);
    if (pick.z > 0) color.b = color.a;
    color.a = 1;
}
