// Preloaded on Linux by ./host/lean-check to count what a program asks of the GPU. Prints one
// line at exit. The counts show copies that the pixels cannot.
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <stdio.h>

static int blits, copy_passes, submissions;

static void *next(const char *name) { return dlsym(RTLD_NEXT, name); }

void SDL_BlitGPUTexture(SDL_GPUCommandBuffer *cmd, const SDL_GPUBlitInfo *info) {
    void (*call)(SDL_GPUCommandBuffer *, const SDL_GPUBlitInfo *);
    *(void **)&call = next("SDL_BlitGPUTexture");
    ++blits;
    call(cmd, info);
}

SDL_GPUCopyPass *SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer *cmd) {
    SDL_GPUCopyPass *(*call)(SDL_GPUCommandBuffer *);
    *(void **)&call = next("SDL_BeginGPUCopyPass");
    ++copy_passes;
    return call(cmd);
}

bool SDL_SubmitGPUCommandBuffer(SDL_GPUCommandBuffer *cmd) {
    bool (*call)(SDL_GPUCommandBuffer *);
    *(void **)&call = next("SDL_SubmitGPUCommandBuffer");
    ++submissions;
    return call(cmd);
}

__attribute__((destructor)) static void report(void) {
    printf("blits %d, copy passes %d, submissions %d\n", blits, copy_passes, submissions);
}
