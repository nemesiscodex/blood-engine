// Binding numbers of the optional inputs. Include this file after #version.
// They differ between Vulkan and Metal, so pass -DMSL before spirv-cross. compile.sh does.
#ifndef BLOOD_BINDINGS_GLSL
#define BLOOD_BINDINGS_GLSL

// surface.frag, its numbered variants and post.frag, all in set 2. The numbers never move,
// whatever else the session uses.
//   layout(set=2, binding=EXTRA(0)) uniform sampler3D light;
#define EXTRA(n) (4 + (n)) // Texture n of Gpu.textures, 0 to 7.

#endif
