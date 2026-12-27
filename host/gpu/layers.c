#include "layers.h"

// Indexed by the FORMAT constants in gpu.blood. block is the side of one encoded square.
static const struct { SDL_GPUTextureFormat format; const char *name; Uint32 block; } formats[] = {
    { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, "RGBA8", 1 },
    { SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, "BC7", 4 },
    { SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM, "BC5", 4 },
};

Uint32 mip_levels(Uint32 width, Uint32 height) {
    Uint32 levels = 1;
    for (Uint32 n = SDL_max(width, height); n > 1; n >>= 1) ++levels;
    return levels;
}

static ImageSize level_size(const TextureArray *array, Uint32 level) {
    return (ImageSize){ SDL_max(1u, array->size.width >> level), SDL_max(1u, array->size.height >> level) };
}

static Uint32 level_bytes(const TextureArray *array, Uint32 level) {
    ImageSize size = level_size(array, level);
    return SDL_CalculateGPUTextureFormatSize(formats[array->format].format, size.width, size.height, 1);
}

// Bytes the caller supplies per layer. MAX_SIDE keeps the sum of a whole chain within a u32.
static Uint32 layer_bytes(const TextureArray *array) {
    Uint32 bytes = 0, supplied = SDL_max(1u, array->levels);
    for (Uint32 level = 0; level < supplied; ++level) bytes += level_bytes(array, level);
    return bytes;
}

bool layers_valid(const TextureArray *arrays, size_t count) {
    if (!arrays || count < 2 || count > MAX_ARRAYS)
        return SDL_SetError("surface_layers takes 2 or 3 texture arrays, not %zu", count);
    for (size_t i = 0; i < count; ++i) {
        TextureArray a = arrays[i];
        if (a.format >= SDL_arraysize(formats))
            return SDL_SetError("array %zu has unknown texture format %u", i, a.format);
        if (!a.size.width || !a.size.height || a.size.width > MAX_SIDE || a.size.height > MAX_SIDE)
            return SDL_SetError("array %zu is %ux%u, but each side must be 1 to %d", i, a.size.width, a.size.height, MAX_SIDE);
        Uint32 block = formats[a.format].block;
        if (a.size.width % block || a.size.height % block)
            return SDL_SetError("array %zu is %ux%u, but %s sides must be multiples of %u", i,
                                a.size.width, a.size.height, formats[a.format].name, block);
        if (!a.layers || a.layers > MAX_LAYERS)
            return SDL_SetError("array %zu has %u layers, but must have 1 to %d", i, a.layers, MAX_LAYERS);
        if (!a.levels && block > 1)
            return SDL_SetError("array %zu needs levels from the caller: the host cannot make %s mip levels", i,
                                formats[a.format].name);
        Uint32 most = mip_levels(a.size.width, a.size.height);
        if (a.levels > most)
            return SDL_SetError("array %zu has %u levels, but %ux%u allows at most %u", i, a.levels,
                                a.size.width, a.size.height, most);
    }
    return true;
}

bool layers_supported(SDL_GPUDevice *device, const TextureArray *arrays, Uint32 count) {
    for (Uint32 i = 0; i < count; ++i)
        if (!SDL_GPUTextureSupportsFormat(device, formats[arrays[i].format].format, SDL_GPU_TEXTURETYPE_2D_ARRAY,
                                          SDL_GPU_TEXTUREUSAGE_SAMPLER))
            return SDL_SetError("GPU does not support %s textures (array %u)", formats[arrays[i].format].name, i);
    return true;
}

SDL_GPUTextureCreateInfo layers_info(const TextureArray *array) {
    return (SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D_ARRAY, .format = formats[array->format].format,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = array->size.width, .height = array->size.height, .layer_count_or_depth = array->layers,
        .num_levels = array->levels ? array->levels : mip_levels(array->size.width, array->size.height),
    };
}

bool layers_open(Layers *s, SDL_GPUDevice *device, const TextureArray *arrays, Uint32 count,
                 SDL_GPUTexture *const textures[]) {
    SDL_zerop(s);
    Uint32 largest = 0;
    for (Uint32 i = 0; i < count; ++i) {
        s->arrays[i] = arrays[i];
        s->textures[i] = textures[i];
        s->empty[i] = arrays[i].layers;
        largest = SDL_max(largest, layer_bytes(&arrays[i]));
    }
    s->count = count;
    for (int i = 0; i < LAYER_STAGES; ++i) {
        s->stages[i].buffer = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = largest,
        });
        if (!s->stages[i].buffer) return false;
    }
    return true;
}

// SDL reuses a released fence at once, so release it only after it has signaled.
static void release_stage(LayerStage *stage, SDL_GPUDevice *device) {
    if (stage->fence) SDL_ReleaseGPUFence(device, stage->fence);
    if (stage->buffer) SDL_ReleaseGPUTransferBuffer(device, stage->buffer);
    SDL_zerop(stage);
}

void layers_close(Layers *s, SDL_GPUDevice *device) {
    for (int i = 0; i < LAYER_STAGES; ++i) {
        if (s->stages[i].fence) SDL_WaitForGPUFences(device, true, &s->stages[i].fence, 1);
        release_stage(&s->stages[i], device);
    }
}

void layers_trim(Layers *s, SDL_GPUDevice *device) {
    for (int i = 0; i < LAYER_STAGES; ++i)
        if (!s->stages[i].fence || SDL_QueryGPUFence(device, s->stages[i].fence)) release_stage(&s->stages[i], device);
}

static bool all_filled(const Layers *s) {
    return !s->empty[0] && !s->empty[1] && !s->empty[2];
}

bool layers_fill(Layers *s, SDL_GPUDevice *device, Uint32 array, Uint32 layer, const Uint8 *data, size_t bytes) {
    if (!s->count) return SDL_SetError("layer requires a session from surface_layers");
    if (array >= s->count) return SDL_SetError("array %u does not exist: the session has %u", array, s->count);
    const TextureArray *a = &s->arrays[array];
    if (layer >= a->layers)
        return SDL_SetError("array %u layer %u does not exist: the array has %u", array, layer, a->layers);
    if (s->filled[array][layer]) return SDL_SetError("array %u layer %u is already filled", array, layer);
    Uint32 supplied = SDL_max(1u, a->levels);
    if (!data || bytes != layer_bytes(a))
        return SDL_SetError("array %u layer %u has %zu bytes, but must have %u (%ux%u %s, supplied levels: %u)",
                            array, layer, bytes, layer_bytes(a), a->size.width, a->size.height,
                            formats[a->format].name, supplied);

    LayerStage *stage = &s->stages[s->stage];
    if (stage->fence) {
        // Wait for the oldest upload instead of adding staging memory.
        if (!SDL_WaitForGPUFences(device, true, &stage->fence, 1)) return false;
        SDL_ReleaseGPUFence(device, stage->fence);
        stage->fence = NULL;
    }
    void *staging = SDL_MapGPUTransferBuffer(device, stage->buffer, false);
    if (!staging) return false;
    SDL_memcpy(staging, data, bytes);
    SDL_UnmapGPUTransferBuffer(device, stage->buffer);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    if (!cmd) return false;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    Uint32 offset = 0;
    for (Uint32 level = 0; level < supplied; ++level) {
        ImageSize size = level_size(a, level);
        // Without cycling, the other layers and levels stay intact.
        SDL_UploadToGPUTexture(copy,
            &(SDL_GPUTextureTransferInfo){ .transfer_buffer = stage->buffer, .offset = offset },
            &(SDL_GPUTextureRegion){
                .texture = s->textures[array], .mip_level = level, .layer = layer,
                .w = size.width, .h = size.height, .d = 1,
            }, false);
        offset += level_bytes(a, level);
    }
    SDL_EndGPUCopyPass(copy);
    // SDL makes the mip levels of a whole array at once, so wait for its last layer.
    if (!a->levels && s->empty[array] == 1 && layers_info(a).num_levels > 1)
        SDL_GenerateMipmapsForGPUTexture(cmd, s->textures[array]);
    if (!(stage->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd))) return false;
    s->stage = (s->stage + 1) % LAYER_STAGES;
    s->filled[array][layer] = true;
    --s->empty[array];
    return true;
}

bool layers_complete(const Layers *s) {
    if (all_filled(s)) return true;
    Uint32 array = 0, layer = 0;
    while (!s->empty[array]) ++array;
    while (s->filled[array][layer]) ++layer;
    return SDL_SetError("frame needs every layer: array %u layer %u is empty, %u in total", array, layer,
                        s->empty[0] + s->empty[1] + s->empty[2]);
}
