#include "uploads.h"

// Double the storage until it holds count items, so that steady use stops allocating.
static bool grow(void **items, Uint32 *room, Uint32 count, size_t size) {
    if (count <= *room) return true;
    Uint32 next = *room > UINT32_MAX / 2 ? count : SDL_max(*room * 2, count);
    void *grown = SDL_realloc(*items, next * size);
    if (!grown) return SDL_OutOfMemory();
    *items = grown;
    *room = next;
    return true;
}

bool uploads_add(Uploads *s, Uint32 offset, const void *data, Uint32 bytes) {
    if (bytes > UINT32_MAX - s->bytes) return SDL_SetError("too many bytes wait for the next frame");
    if (!grow((void **)&s->data, &s->capacity, s->bytes + bytes, 1) ||
        !grow((void **)&s->ranges, &s->room, s->count + 1, sizeof(UploadRange))) return false;
    SDL_memcpy(s->data + s->bytes, data, bytes);
    UploadRange *last = s->count ? &s->ranges[s->count - 1] : NULL;
    if (last && last->offset + last->bytes == offset) last->bytes += bytes;
    else s->ranges[s->count++] = (UploadRange){ .offset = offset, .bytes = bytes };
    s->bytes += bytes;
    return true;
}

bool uploads_stage(Uploads *s, SDL_GPUDevice *device) {
    if (!s->bytes) return true;
    if (s->bytes > s->staging_bytes) {
        SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = s->capacity,
        });
        if (!staging) return false;
        // SDL defers this release until earlier submissions finish.
        if (s->staging) SDL_ReleaseGPUTransferBuffer(device, s->staging);
        s->staging = staging;
        s->staging_bytes = s->capacity;
    }
    // Earlier submissions can still read the staging buffer, so always cycle it.
    void *p = SDL_MapGPUTransferBuffer(device, s->staging, true);
    if (!p) return false;
    SDL_memcpy(p, s->data, s->bytes);
    SDL_UnmapGPUTransferBuffer(device, s->staging);
    return true;
}

void uploads_copy(const Uploads *s, SDL_GPUCopyPass *pass, SDL_GPUBuffer *buffer) {
    Uint32 from = 0;
    // SDL runs the copies of one pass in order, so a later range wins where two overlap.
    for (Uint32 i = 0; i < s->count; ++i) {
        UploadRange r = s->ranges[i];
        SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = s->staging, .offset = from },
            &(SDL_GPUBufferRegion){ .buffer = buffer, .offset = r.offset, .size = r.bytes }, false);
        from += r.bytes;
    }
}

void uploads_clear(Uploads *s) {
    s->bytes = s->count = 0;
}

void uploads_close(Uploads *s, SDL_GPUDevice *device) {
    if (s->staging) SDL_ReleaseGPUTransferBuffer(device, s->staging);
    SDL_free(s->data);
    SDL_free(s->ranges);
    SDL_zerop(s);
}

SDL_GPUBuffer *fixed_buffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, const void *data, Uint32 bytes) {
    SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(device, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = bytes });
    SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
    });
    bool done = false;
    void *p = buffer && staging ? SDL_MapGPUTransferBuffer(device, staging, false) : NULL;
    if (p) {
        SDL_memcpy(p, data, bytes);
        SDL_UnmapGPUTransferBuffer(device, staging);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        if (cmd) {
            SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
            SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = staging },
                &(SDL_GPUBufferRegion){ .buffer = buffer, .size = bytes }, false);
            SDL_EndGPUCopyPass(pass);
            done = SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    if (staging) SDL_ReleaseGPUTransferBuffer(device, staging);
    if (done) return buffer;
    if (buffer) SDL_ReleaseGPUBuffer(device, buffer);
    return NULL;
}
