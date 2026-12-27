#include "code.h"

bool uses_metal(SDL_GPUDevice *device) { return SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_MSL; }

Uint8 *shader_code(SDL_GPUDevice *device, const char *name, const char *kind, size_t *size) {
    bool metal = uses_metal(device);
    const char *base = SDL_GetBasePath();
    char *path = NULL;
    if (!base || SDL_asprintf(&path, "%s%s%s%s", base, name, kind, metal ? ".metal" : ".spv") < 0) return NULL;
    Uint8 *code = SDL_LoadFile(path, size);
    SDL_free(path);
    if (!code) return NULL;
    // SPIR-V starts with a five-word header. Check size and magic before passing it to the driver.
    if (!*size || (!metal && (*size < 20 || *size % 4 || SDL_memcmp(code, "\x03\x02\x23\x07", 4)))) {
        SDL_SetError("invalid shader: %s%s", name, kind);
        SDL_free(code);
        return NULL;
    }
    return code;
}
