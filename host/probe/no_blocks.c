// Preloaded on Linux by ./host/check to act as a GPU without block compression.
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <dlfcn.h>

bool SDL_GPUTextureSupportsFormat(SDL_GPUDevice *device, SDL_GPUTextureFormat format,
                                  SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage) {
    if (format == SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM || format == SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM) return false;
    bool (*query)(SDL_GPUDevice *, SDL_GPUTextureFormat, SDL_GPUTextureType, SDL_GPUTextureUsageFlags);
    *(void **)&query = dlsym(RTLD_NEXT, "SDL_GPUTextureSupportsFormat");
    return query(device, format, type, usage);
}
