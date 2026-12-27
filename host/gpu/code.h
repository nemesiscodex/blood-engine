#pragma once
#include "facts.h"

// Load NAME followed by kind, such as ".frag", from beside the executable: MSL source on Metal,
// SPIR-V elsewhere. Free the result with SDL_free. NULL sets SDL_GetError.
Uint8 *shader_code(SDL_GPUDevice *device, const char *name, const char *kind, size_t *size);
bool uses_metal(SDL_GPUDevice *device);
// Load one shader and read its facts unless that is NULL. metal_entry names its function on
// Metal. It is main elsewhere.
SDL_GPUShader *load_shader(SDL_GPUDevice *device, const char *name, const char *kind, const char *metal_entry,
                           SDL_GPUShaderStage stage, Uint32 uniforms, Uint32 samplers, Uint32 storage, ShaderFacts *facts);
