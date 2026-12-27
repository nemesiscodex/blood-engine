#include "tables.h"

// Copy bytes, or zeros without data, into one buffer. Earlier submissions can still read the
// staging buffer, so always cycle it.
static bool copy(Tables *s, SDL_GPUDevice *device, Uint32 table, Uint32 offset, const void *data, Uint32 bytes) {
    if (bytes > s->staging_bytes) {
        Uint32 size = SDL_max(bytes, SDL_min(s->staging_bytes * 2, (Uint32)MAX_TABLE_VALUES * 4));
        SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size,
        });
        if (!staging) return false;
        // SDL defers this release until earlier submissions finish.
        if (s->staging) SDL_ReleaseGPUTransferBuffer(device, s->staging);
        s->staging = staging;
        s->staging_bytes = size;
    }
    void *p = SDL_MapGPUTransferBuffer(device, s->staging, true);
    if (!p) return false;
    if (data) SDL_memcpy(p, data, bytes);
    else SDL_memset(p, 0, bytes);
    SDL_UnmapGPUTransferBuffer(device, s->staging);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    if (!cmd) return false;
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    // Without cycling, the other values stay intact.
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = s->staging },
        &(SDL_GPUBufferRegion){ .buffer = s->buffers[table], .offset = offset, .size = bytes }, false);
    SDL_EndGPUCopyPass(pass);
    return SDL_SubmitGPUCommandBuffer(cmd);
}

bool tables_open(Tables *s, SDL_GPUDevice *device, const Uint32 *values, size_t count) {
    SDL_zerop(s);
    if (!values || !count || count > MAX_TABLES)
        return SDL_SetError("tables takes 1 to %d lengths, not %zu", MAX_TABLES, count);
    for (size_t i = 0; i < count; ++i)
        if (!values[i] || values[i] > MAX_TABLE_VALUES)
            return SDL_SetError("table %zu has %u values, but must have 1 to %d", i, values[i], MAX_TABLE_VALUES);
    s->count = (Uint32)count;
    for (Uint32 i = 0; i < s->count; ++i) {
        s->values[i] = values[i];
        s->buffers[i] = SDL_CreateGPUBuffer(device, &(SDL_GPUBufferCreateInfo){
            .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ,
            .size = values[i] * 4,
        });
        if (!s->buffers[i] || !copy(s, device, i, 0, NULL, values[i] * 4)) {
            tables_close(s, device);
            return false;
        }
    }
    return true;
}

void tables_close(Tables *s, SDL_GPUDevice *device) {
    for (Uint32 i = 0; i < s->count; ++i)
        if (s->buffers[i]) SDL_ReleaseGPUBuffer(device, s->buffers[i]);
    if (s->staging) SDL_ReleaseGPUTransferBuffer(device, s->staging);
    SDL_zerop(s);
}

bool tables_patch(Tables *s, SDL_GPUDevice *device, Uint32 table, Uint32 first, const void *values, size_t count) {
    if (table >= s->count) return SDL_SetError("table %u does not exist: the session has %u", table, s->count);
    if (!values || !count || first > s->values[table] || count > s->values[table] - first)
        return SDL_SetError("table patch of %zu values from %u must be nonempty and within the %u of table %u",
                            count, first, s->values[table], table);
    return copy(s, device, table, first * 4, values, (Uint32)count * 4);
}
