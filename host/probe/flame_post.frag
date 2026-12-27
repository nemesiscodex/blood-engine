#version 450
// Copy the scene. Alpha and the second output must have survived every blended layer.
layout(set=2,binding=0) uniform sampler2D first;
layout(set=2,binding=1) uniform sampler2D second;
layout(location=0) out vec4 color;

void main() {
    ivec2 at = min(ivec2(gl_FragCoord.xy), textureSize(first, 0) - 1); // Target.scale can shrink the scene.
    vec4 scene = texelFetch(first, at, 0);
    vec4 other = texelFetch(second, at, 0); // 0.25 from every surface, 0 where nothing was drawn.
    bool kept = scene.a == 1 && other == vec4(other.x) && (other.x == 0.25 || other.x == 0);
#ifdef COPY
    kept = true; // The second output holds distances here.
#endif
    color = kept ? vec4(scene.rgb, 1) : vec4(1);
}
