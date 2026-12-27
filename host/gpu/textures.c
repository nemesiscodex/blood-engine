#include "textures.h"

SDL_COMPILE_TIME_ASSERT(extra_texture_size, sizeof(ExtraTexture) == 40);

enum { MAX_ARRAY_LAYERS = 256, MAX_3D_SIDE = 2048, OFFSET_ALIGNMENT = 16 };

// Indexed by the FORMAT constants in gpu.blood and textures.blood.
static const struct { SDL_GPUTextureFormat format; const char *name; Uint32 block; } formats[] = {
    { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, "RGBA8", 1 },
    { SDL_GPU_TEXTUREFORMAT_BC7_RGBA_UNORM, "BC7", 4 },
    { SDL_GPU_TEXTUREFORMAT_BC5_RG_UNORM, "BC5", 4 },
    { SDL_GPU_TEXTUREFORMAT_R8_UNORM, "R8", 1 },
    { SDL_GPU_TEXTUREFORMAT_R8G8_UNORM, "RG8", 1 },
    { SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, "RGBA16F", 1 },
    { SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, "R11G11B10F", 1 },
    { SDL_GPU_TEXTUREFORMAT_D16_UNORM, "D16", 1 },
    { SDL_GPU_TEXTUREFORMAT_BC4_R_UNORM, "BC4", 4 },
    { SDL_GPU_TEXTUREFORMAT_BC6H_RGB_UFLOAT, "BC6H", 4 },
};

// Indexed by the SHAPE constants.
static const struct { SDL_GPUTextureType type; const char *name; Uint32 most_layers, side; } shapes[SHAPES] = {
    { SDL_GPU_TEXTURETYPE_2D, "2D", 1, MAX_SIDE },
    { SDL_GPU_TEXTURETYPE_2D_ARRAY, "2D array", MAX_ARRAY_LAYERS, MAX_SIDE },
    { SDL_GPU_TEXTURETYPE_3D, "3D", MAX_3D_SIDE, MAX_3D_SIDE },
    { SDL_GPU_TEXTURETYPE_CUBE, "cube", 6, MAX_SIDE },
};

typedef struct { Uint32 width, height, depth; } Extent;

static Extent level_extent(const ExtraTexture *t, Uint32 level) {
    return (Extent){
        SDL_max(1u, t->size.width >> level), SDL_max(1u, t->size.height >> level),
        t->shape == SHAPE_3D ? SDL_max(1u, t->layers >> level) : 1,
    };
}

static Uint32 slice_bytes(const ExtraTexture *t, Uint32 level) {
    Extent e = level_extent(t, level);
    return SDL_CalculateGPUTextureFormatSize(formats[t->format].format, e.width, e.height, 1);
}

// Calls that fill the whole texture. A 3D texture takes one slice of one level per call.
static Uint32 layer_count(const ExtraTexture *t) {
    if (t->shape != SHAPE_3D) return t->layers;
    Uint32 slices = 0;
    for (Uint32 level = 0; level < t->levels; ++level) slices += level_extent(t, level).depth;
    return slices;
}

// The part of a texture that one call fills: levels [first, end), all at one array layer or slice.
typedef struct { Uint32 first, end, slice; } Piece;

static Piece piece(const ExtraTexture *t, Uint32 layer) {
    if (t->shape != SHAPE_3D) return (Piece){ .end = t->levels, .slice = layer };
    Uint32 level = 0;
    for (Uint32 depth; layer >= (depth = level_extent(t, level).depth); ++level) layer -= depth;
    return (Piece){ .first = level, .end = level + 1, .slice = layer };
}

static Uint32 piece_bytes(const ExtraTexture *t, Piece p) {
    Uint32 bytes = 0;
    for (Uint32 level = p.first; level < p.end; ++level) bytes += slice_bytes(t, level);
    return bytes;
}

static bool valid(const ExtraTexture *t, size_t i) {
    if (t->shape >= SHAPES) return SDL_SetError("texture %zu has unknown shape %u", i, t->shape);
    if (t->format >= SDL_arraysize(formats)) return SDL_SetError("texture %zu has unknown format %u", i, t->format);
    Uint32 w = t->size.width, h = t->size.height, side = shapes[t->shape].side, block = formats[t->format].block;
    if (!w || !h || w > side || h > side)
        return SDL_SetError("texture %zu is %ux%u, but each side of a %s texture must be 1 to %u", i, w, h,
                            shapes[t->shape].name, side);
    if (w % block || h % block)
        return SDL_SetError("texture %zu is %ux%u, but %s sides must be multiples of %u", i, w, h,
                            formats[t->format].name, block);
    if (t->shape == SHAPE_CUBE ? t->layers != 6 : !t->layers || t->layers > shapes[t->shape].most_layers)
        return SDL_SetError("texture %zu has %u layers, but a %s texture must have %s%u", i, t->layers,
                            shapes[t->shape].name, t->shape == SHAPE_CUBE || t->shape == SHAPE_2D ? "" : "1 to ",
                            shapes[t->shape].most_layers);
    if (t->shape == SHAPE_CUBE && w != h)
        return SDL_SetError("texture %zu is %ux%u, but a cube texture must be square", i, w, h);
    Uint32 most = mip_levels(t->shape == SHAPE_3D ? SDL_max(w, t->layers) : w, h);
    if (!t->levels || t->levels > most)
        return SDL_SetError("texture %zu has %u levels, but must have 1 to %u", i, t->levels, most);
    if (t->filter > 1 || t->wrap > 1 || t->written > 1 || t->compute_only > 1)
        return SDL_SetError("texture %zu: filter, wrap, written and compute_only must be 0 or 1", i);
    if (t->written && t->shape != SHAPE_2D && t->shape != SHAPE_3D)
        return SDL_SetError("texture %zu is a %s texture, but compute passes write only 2D and 3D ones", i,
                            shapes[t->shape].name);
    return true;
}

static SDL_GPUTextureCreateInfo create_info(const ExtraTexture *t) {
    return (SDL_GPUTextureCreateInfo){
        .type = shapes[t->shape].type, .format = formats[t->format].format,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (t->written ? SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE : 0),
        .width = t->size.width, .height = t->size.height,
        .layer_count_or_depth = t->layers, .num_levels = t->levels,
    };
}

static SDL_GPUSampler *create_sampler(SDL_GPUDevice *device, const ExtraTexture *t) {
    SDL_GPUFilter filter = t->filter ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
    SDL_GPUSamplerAddressMode wrap = t->wrap ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    return SDL_CreateGPUSampler(device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = filter, .mag_filter = filter,
        .mipmap_mode = t->filter ? SDL_GPU_SAMPLERMIPMAPMODE_NEAREST : SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u = wrap, .address_mode_v = wrap, .address_mode_w = wrap, .max_lod = (float)(t->levels - 1),
    });
}

static SDL_GPUTextureRegion region(const Textures *s, Uint32 texture, Uint32 level, Uint32 slice) {
    const ExtraTexture *t = &s->items[texture];
    Extent e = level_extent(t, level);
    bool volume = t->shape == SHAPE_3D;
    return (SDL_GPUTextureRegion){
        .texture = s->bindings[texture].texture, .mip_level = level,
        .layer = volume ? 0 : slice, .z = volume ? slice : 0, .w = e.width, .h = e.height, .d = 1,
    };
}

// Compute passes may leave parts untouched or first run later, so give these a known content.
static bool clear_written(const Textures *s, SDL_GPUDevice *device) {
    Uint32 bytes = 0;
    for (Uint32 i = 0; i < s->count; ++i)
        if (s->items[i].written) bytes = SDL_max(bytes, slice_bytes(&s->items[i], 0));
    if (!bytes) return true;
    SDL_GPUTransferBuffer *zeros = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
    });
    void *p = zeros ? SDL_MapGPUTransferBuffer(device, zeros, false) : NULL;
    bool done = false;
    if (p) {
        SDL_memset(p, 0, bytes);
        SDL_UnmapGPUTransferBuffer(device, zeros);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        if (cmd) {
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
            for (Uint32 i = 0; i < s->count; ++i) {
                const ExtraTexture *t = &s->items[i];
                for (Uint32 level = 0; t->written && level < t->levels; ++level)
                    for (Uint32 slice = 0; slice < level_extent(t, level).depth; ++slice) {
                        SDL_GPUTextureRegion to = region(s, i, level, slice);
                        SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = zeros }, &to, false);
                    }
            }
            SDL_EndGPUCopyPass(copy);
            done = SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    if (zeros) SDL_ReleaseGPUTransferBuffer(device, zeros);
    return done;
}

bool textures_open(Textures *s, SDL_GPUDevice *device, const ExtraTexture *items, size_t count, bool compared) {
    SDL_zerop(s);
    if (!items || !count || count > MAX_TEXTURES)
        return SDL_SetError("textures takes 1 to %d descriptions, not %zu", MAX_TEXTURES, count);
    for (size_t i = 0; i < count; ++i)
        if (!valid(&items[i], i)) return false;
    Uint32 shared = COMPARE_SLOT - FIRST_TEXTURE_SLOT;
    if (compared && count > shared && !items[shared].compute_only)
        return SDL_SetError("texture %u shares its slot with the shadow comparison sampler of SHADOW_D16. Move it, "
                            "or set compute_only if no fragment shader reads it", shared);
    for (size_t i = 0; i < count; ++i) {
        SDL_GPUTextureCreateInfo info = create_info(&items[i]);
        if (!SDL_GPUTextureSupportsFormat(device, info.format, info.type, SDL_GPU_TEXTUREUSAGE_SAMPLER))
            return SDL_SetError("GPU does not support %s textures (texture %zu, %s)", formats[items[i].format].name, i,
                                shapes[items[i].shape].name);
        if (!SDL_GPUTextureSupportsFormat(device, info.format, info.type, info.usage))
            return SDL_SetError("GPU compute passes cannot write %s textures (texture %zu, %s)",
                                formats[items[i].format].name, i, shapes[items[i].shape].name);
    }
    Uint32 largest = 0;
    s->count = (Uint32)count;
    for (Uint32 i = 0; i < s->count; ++i) {
        const ExtraTexture *t = &s->items[i];
        s->items[i] = items[i];
        SDL_GPUTextureCreateInfo info = create_info(t);
        if (!(s->bindings[i].texture = SDL_CreateGPUTexture(device, &info))) goto fail;
        if (!(s->bindings[i].sampler = create_sampler(device, t))) goto fail;
        if (t->written) continue;
        s->empty[i] = layer_count(t);
        if (!(s->filled[i] = SDL_calloc(s->empty[i], sizeof(bool)))) goto fail;
        largest = SDL_max(largest, piece_bytes(t, piece(t, 0)) + t->levels * OFFSET_ALIGNMENT);
    }
    if (largest && !staging_open(&s->staging, device, largest)) goto fail;
    if (!clear_written(s, device)) goto fail;
    return true;
fail:
    textures_close(s, device);
    return false;
}

void textures_close(Textures *s, SDL_GPUDevice *device) {
    staging_close(&s->staging, device);
    for (Uint32 i = 0; i < s->count; ++i) {
        if (s->bindings[i].texture) SDL_ReleaseGPUTexture(device, s->bindings[i].texture);
        if (s->bindings[i].sampler) SDL_ReleaseGPUSampler(device, s->bindings[i].sampler);
        SDL_free(s->filled[i]);
    }
    SDL_zerop(s);
}

bool textures_fill(Textures *s, SDL_GPUDevice *device, Uint32 texture, Uint32 layer, const Uint8 *data, size_t bytes) {
    if (texture >= s->count) return SDL_SetError("texture %u does not exist: the session has %u", texture, s->count);
    const ExtraTexture *t = &s->items[texture];
    if (t->written) return SDL_SetError("texture %u is written by compute passes and takes no layers", texture);
    if (layer >= layer_count(t))
        return SDL_SetError("texture %u layer %u does not exist: it has %u", texture, layer, layer_count(t));
    Piece p = piece(t, layer);
    if (!data || bytes != piece_bytes(t, p))
        return SDL_SetError("texture %u layer %u has %zu bytes, but must have %u (%s, levels %u to %u)", texture, layer,
                            bytes, piece_bytes(t, p), formats[t->format].name, p.first, p.end - 1);

    SDL_GPUTransferBuffer *staging;
    Uint8 *to = staging_map(&s->staging, device, &staging);
    if (!to) return false;
    // Copies of depth formats must start at multiples of four bytes, which small levels miss.
    Uint32 offset = 0;
    for (Uint32 level = p.first; level < p.end; ++level) {
        Uint32 size = slice_bytes(t, level);
        SDL_memcpy(to + offset, data, size);
        data += size;
        offset += (size + OFFSET_ALIGNMENT - 1) / OFFSET_ALIGNMENT * OFFSET_ALIGNMENT;
    }
    SDL_UnmapGPUTransferBuffer(device, staging);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
    if (!cmd) return false;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    offset = 0;
    for (Uint32 level = p.first; level < p.end; ++level) {
        SDL_GPUTextureRegion target = region(s, texture, level, p.slice);
        // Without cycling, the other layers and levels stay intact.
        SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = staging, .offset = offset },
                               &target, false);
        offset += (slice_bytes(t, level) + OFFSET_ALIGNMENT - 1) / OFFSET_ALIGNMENT * OFFSET_ALIGNMENT;
    }
    SDL_EndGPUCopyPass(copy);
    if (!staging_submit(&s->staging, cmd)) return false;
    if (!s->filled[texture][layer]) --s->empty[texture];
    s->filled[texture][layer] = true;
    return true;
}

bool textures_complete(const Textures *s) {
    Uint32 texture = s->count, total = 0;
    for (Uint32 i = s->count; i-- > 0;) {
        total += s->empty[i];
        if (s->empty[i]) texture = i;
    }
    if (!total) return true;
    Uint32 layer = 0;
    while (s->filled[texture][layer]) ++layer;
    return SDL_SetError("frame needs every texture layer: texture %u layer %u is empty, %u in total", texture, layer, total);
}

void textures_trim(Textures *s, SDL_GPUDevice *device) { staging_trim(&s->staging, device); }

void textures_bind(const Textures *s, SDL_GPURenderPass *pass, const SDL_GPUTextureSamplerBinding *filler) {
    SDL_GPUTextureSamplerBinding slots[FRAGMENT_SLOTS - 2];
    for (int i = 0; i < FRAGMENT_SLOTS - 2; ++i) slots[i] = *filler;
    for (Uint32 i = 0; i < SDL_min(s->count, SURFACE_TEXTURES); ++i) slots[FIRST_TEXTURE_SLOT - 2 + i] = s->bindings[i];
    SDL_BindGPUFragmentSamplers(pass, 2, slots, SDL_arraysize(slots));
}
