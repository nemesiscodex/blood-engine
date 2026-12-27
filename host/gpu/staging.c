#include "staging.h"

static bool reserve(Stage *stage, SDL_GPUDevice *device, Uint32 bytes) {
    if (!stage->buffer)
        stage->buffer = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
        });
    return stage->buffer != NULL;
}

// SDL reuses a released fence at once, so release it only after it has signaled.
static void release(Stage *stage, SDL_GPUDevice *device) {
    if (stage->fence) SDL_ReleaseGPUFence(device, stage->fence);
    if (stage->buffer) SDL_ReleaseGPUTransferBuffer(device, stage->buffer);
    SDL_zerop(stage);
}

bool staging_open(Staging *s, SDL_GPUDevice *device, Uint32 bytes) {
    SDL_zerop(s);
    s->bytes = bytes;
    for (int i = 0; i < STAGES; ++i)
        if (!reserve(&s->stages[i], device, bytes)) return false;
    return true;
}

void *staging_map(Staging *s, SDL_GPUDevice *device, SDL_GPUTransferBuffer **buffer) {
    Stage *stage = &s->stages[s->next];
    if (stage->fence) {
        // Wait for the oldest upload instead of adding staging memory.
        if (!SDL_WaitForGPUFences(device, true, &stage->fence, 1)) return NULL;
        SDL_ReleaseGPUFence(device, stage->fence);
        stage->fence = NULL;
    }
    if (!reserve(stage, device, s->bytes)) return NULL;
    *buffer = stage->buffer;
    return SDL_MapGPUTransferBuffer(device, stage->buffer, false);
}

bool staging_submit(Staging *s, SDL_GPUCommandBuffer *cmd) {
    if (!(s->stages[s->next].fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd))) return false;
    s->next = (s->next + 1) % STAGES;
    return true;
}

void staging_trim(Staging *s, SDL_GPUDevice *device) {
    for (int i = 0; i < STAGES; ++i)
        if (!s->stages[i].fence || SDL_QueryGPUFence(device, s->stages[i].fence)) release(&s->stages[i], device);
}

void staging_close(Staging *s, SDL_GPUDevice *device) {
    for (int i = 0; i < STAGES; ++i) {
        if (s->stages[i].fence) SDL_WaitForGPUFences(device, true, &s->stages[i].fence, 1);
        release(&s->stages[i], device);
    }
}
