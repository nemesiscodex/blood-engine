// Binding numbers of the optional inputs. Include this file after #version. In a compute shader,
// first define INPUTS as the number of inputs that Gpu.pass gets.
// They differ between Vulkan and Metal, so pass -DMSL before spirv-cross. compile.sh does.
#ifndef BLOOD_BINDINGS_GLSL
#define BLOOD_BINDINGS_GLSL

#ifdef INPUTS

// NAME.comp of Gpu.pass. Declare Gpu.params and the pass's own values as uniform blocks in set 2,
// bindings 0 and 1, on both platforms.
//   layout(set=0, binding=INPUT(0)) uniform sampler3D cells;
#define INPUT(n) (n) // Input n of the pass.
//   layout(set=1, binding=OUTPUT(0), rgba16f) uniform writeonly image3D result;
//   layout(std430, set=0, binding=TABLE(0)) readonly buffer Lights { vec4 lights[]; };
#define TABLE_SET 0 // For files that both kinds of shader include.
#ifdef MSL
#define OUTPUT(n) (INPUTS + (n)) // Metal counts textures of both kinds together
#define TABLE(n) (2 + (n))       // and buffers after both uniform blocks.
#else
#define OUTPUT(n) (n)            // Output n of the pass.
#define TABLE(n) (INPUTS + (n))  // Table n of Gpu.tables.
#endif

#else

// surface.frag, its numbered variants and post.frag, all in set 2. The numbers never move,
// whatever else the session uses.
//   layout(set=2, binding=EXTRA(0)) uniform sampler3D light;
#define EXTRA(n) (4 + (n)) // Texture n of Gpu.textures, 0 to 7, or to 6 with SHADOW_D16.
// The shadow faces of a session with Target.shadow_format: SHADOW_D16, compared by the hardware.
// This takes the slot of EXTRA(7). In surface.frag and its numbered variants only.
//   layout(set=2, binding=SHADOW_COMPARE) uniform sampler2DShadow compared;
#define SHADOW_COMPARE 11
//   layout(std430, set=2, binding=TABLE(0)) readonly buffer Colors { vec4 colors[]; };
#define TABLE_SET 2
#ifdef MSL
#define TABLE(n) (1 + (n)) // Metal counts buffers apart from textures, the uniform block first.
#else
#define TABLE(n) (12 + (n)) // Table n of Gpu.tables, 0 to 3.
#endif

#endif

#endif
