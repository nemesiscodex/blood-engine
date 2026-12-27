#pragma once
#include <SDL3/SDL.h>

// Load NAME followed by kind, such as ".frag", from beside the executable: MSL source on Metal,
// SPIR-V elsewhere. Free the result with SDL_free. NULL sets SDL_GetError.
Uint8 *shader_code(SDL_GPUDevice *device, const char *name, const char *kind, size_t *size);
bool uses_metal(SDL_GPUDevice *device);
