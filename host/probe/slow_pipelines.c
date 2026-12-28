// Preloaded on Linux by ./host/check to act as a driver that takes 200 ms for each pipeline of another thread.
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <sys/syscall.h>
#include <unistd.h>

SDL_GPUGraphicsPipeline *SDL_CreateGPUGraphicsPipeline(SDL_GPUDevice *device, const SDL_GPUGraphicsPipelineCreateInfo *info) {
    SDL_GPUGraphicsPipeline *(*create)(SDL_GPUDevice *, const SDL_GPUGraphicsPipelineCreateInfo *);
    *(void **)&create = dlsym(RTLD_NEXT, "SDL_CreateGPUGraphicsPipeline");
    if (syscall(SYS_gettid) != getpid()) SDL_Delay(200);
    return create(device, info);
}
