// Preloaded on Linux by ./host/lean-check to see what a window gets and how. It counts calls and
// prints them at exit. In place of the window's image, which nothing can read back, it hands out
// a texture of the same size and format. It appends the bytes of each one shown without a capture
// to the file WINDOW_IMAGES.
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

static int blits, copy_passes, submissions;
static SDL_GPUDevice *device;
static SDL_GPUTexture *image;
static SDL_GPUTransferBuffer *download;
static Uint32 width, height;
static bool shown; // The command buffer being recorded has the window's image.

#define NEXT(name) __typeof__(&name) next = (__typeof__(&name))dlsym(RTLD_NEXT, #name)

static void stop(const char *where) {
    fprintf(stderr, "window_calls %s: %s\n", where, SDL_GetError());
    abort();
}

SDL_GPUDevice *SDL_CreateGPUDevice(SDL_GPUShaderFormat formats, bool debug, const char *name) {
    NEXT(SDL_CreateGPUDevice);
    return device = next(formats, debug, name);
}

bool SDL_WaitAndAcquireGPUSwapchainTexture(SDL_GPUCommandBuffer *cmd, SDL_Window *window, SDL_GPUTexture **texture,
                                           Uint32 *w, Uint32 *h) {
    NEXT(SDL_WaitAndAcquireGPUSwapchainTexture);
    if (!next(cmd, window, texture, w, h)) return false;
    if (!*texture) return true;
    if (!image) {
        width = *w;
        height = *h;
        image = SDL_CreateGPUTexture(device, &(SDL_GPUTextureCreateInfo){
            .format = SDL_GetGPUSwapchainTextureFormat(device, window),
            .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width = width, .height = height, .layer_count_or_depth = 1, .num_levels = 1,
        });
        download = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = width * height * 4,
        });
        if (!image || !download) stop("create");
    }
    if (*w != width || *h != height) stop("window size changed");
    *texture = image;
    shown = true;
    return true;
}

static void save_image(void) {
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    NEXT(SDL_BeginGPUCopyPass);
    SDL_GPUCopyPass *pass = next(cmd);
    SDL_DownloadFromGPUTexture(pass, &(SDL_GPUTextureRegion){ .texture = image, .w = width, .h = height, .d = 1 },
        &(SDL_GPUTextureTransferInfo){ .transfer_buffer = download });
    SDL_EndGPUCopyPass(pass);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence || !SDL_WaitForGPUFences(device, true, &fence, 1)) stop("read back");
    SDL_ReleaseGPUFence(device, fence);
    const void *pixels = SDL_MapGPUTransferBuffer(device, download, false);
    FILE *file = pixels ? fopen(getenv("WINDOW_IMAGES"), "ab") : NULL;
    if (!file || fwrite(pixels, 4, width * height, file) != width * height || fclose(file)) stop("write");
    SDL_UnmapGPUTransferBuffer(device, download);
}

// The host submits captured frames and layers this way. The program compares those itself.
SDL_GPUFence *SDL_SubmitGPUCommandBufferAndAcquireFence(SDL_GPUCommandBuffer *cmd) {
    NEXT(SDL_SubmitGPUCommandBufferAndAcquireFence);
    shown = false;
    return next(cmd);
}

bool SDL_SubmitGPUCommandBuffer(SDL_GPUCommandBuffer *cmd) {
    NEXT(SDL_SubmitGPUCommandBuffer);
    ++submissions;
    if (!next(cmd)) return false;
    if (shown) save_image();
    shown = false;
    return true;
}

void SDL_BlitGPUTexture(SDL_GPUCommandBuffer *cmd, const SDL_GPUBlitInfo *info) {
    NEXT(SDL_BlitGPUTexture);
    ++blits;
    next(cmd, info);
}

SDL_GPUCopyPass *SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer *cmd) {
    NEXT(SDL_BeginGPUCopyPass);
    ++copy_passes;
    return next(cmd);
}

void SDL_DestroyGPUDevice(SDL_GPUDevice *closing) {
    NEXT(SDL_DestroyGPUDevice);
    if (image) SDL_ReleaseGPUTexture(closing, image);
    if (download) SDL_ReleaseGPUTransferBuffer(closing, download);
    next(closing);
    printf("blits %d, copy passes %d, submissions %d\n", blits, copy_passes, submissions);
}
