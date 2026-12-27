#include "targets.h"

SDL_COMPILE_TIME_ASSERT(target_size, sizeof(Target) == 56);

// Indexed by the TARGET constants in gpu.blood. Bit 0 of outputs allows the scene, bit 1 the second.
static const struct { SDL_GPUTextureFormat format; const char *name; Uint32 outputs; } formats[] = {
    { SCENE, "RGBA16F", 3 },
    { SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT, "RG11B10F", 1 },
    { COLOR, "RGBA8", 2 },
    { SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, "RG16F", 2 },
};

static Uint32 chosen(const Target *target, Uint32 output) {
    return output ? target->second_format : target->scene_format;
}

bool upscales(const Target *target) {
    return target->upscale && target->scale < 1;
}

static Uint32 scaled(Uint32 side, float scale) {
    return SDL_max(1u, (Uint32)((double)side * scale + 0.5));
}

ImageSize scene_size(const Target *target) {
    return (ImageSize){ scaled(target->width, target->scale), scaled(target->height, target->scale) };
}

SDL_GPUSampleCount sample_count(const Target *target) {
    return target->samples == 4 ? SDL_GPU_SAMPLECOUNT_4
         : target->samples == 2 ? SDL_GPU_SAMPLECOUNT_2 : SDL_GPU_SAMPLECOUNT_1;
}

SDL_GPUTextureFormat output_format(const Target *target, Uint32 output) {
    return target->post ? formats[chosen(target, output)].format : COLOR;
}

bool output_holds_distance(const Target *target, Uint32 channel) {
    SDL_GPUTextureFormat format = output_format(target, 1);
    return format == SCENE || (format == SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT && channel < 2);
}

bool targets_valid(const Target *target) {
    for (Uint32 i = 0; i < 2; ++i) {
        const char *field = i ? "second_format" : "scene_format";
        Uint32 format = chosen(target, i);
        if (format >= SDL_arraysize(formats)) return SDL_SetError("GPU target %s %u is unknown", field, format);
        if (!(formats[format].outputs >> i & 1))
            return SDL_SetError("GPU target %s cannot be %s", field, formats[format].name);
        if (format && !target->post) return SDL_SetError("GPU target %s requires post", field);
    }
    if (target->shadow_format > SHADOW_D16)
        return SDL_SetError("GPU target shadow_format %u is unknown", target->shadow_format);
    if (target->shadow_format && !target->shadow_size)
        return SDL_SetError("GPU target shadow_format requires shadow_size");
    // Written so that NaN fails too.
    if (!(target->scale >= 0.5f && target->scale <= 1))
        return SDL_SetError("GPU target scale must be 0.5 to 1");
    if (target->scale < 1 && !target->post) return SDL_SetError("GPU target scale below 1 requires post");
    if (target->upscale > 1 || (target->upscale && !target->post))
        return SDL_SetError("GPU target upscale must be 0, or 1 with post");
    if (!(target->sharpness >= 0 && target->sharpness <= 1))
        return SDL_SetError("GPU target sharpness must be 0 to 1");
    return true;
}

bool targets_supported(SDL_GPUDevice *device, const Target *target, SDL_GPUTextureFormat depth) {
    SDL_GPUSampleCount samples = sample_count(target);
    for (Uint32 i = 0; i <= target->post; ++i) {
        SDL_GPUTextureFormat format = output_format(target, i);
        const char *name = target->post ? formats[chosen(target, i)].name : "RGBA8";
        if (!SDL_GPUTextureSupportsFormat(device, format, SDL_GPU_TEXTURETYPE_2D,
                                          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER))
            return SDL_SetError("GPU cannot draw into %s", name);
        if (target->samples > 1 && !SDL_GPUTextureSupportsSampleCount(device, format, samples))
            return SDL_SetError("GPU does not support %ux MSAA for %s", target->samples, name);
    }
    if (target->samples > 1 && !SDL_GPUTextureSupportsSampleCount(device, depth, samples))
        return SDL_SetError("GPU does not support %ux MSAA for depth", target->samples);
    if (target->shadow_format == SHADOW_D16 &&
        !SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER))
        return SDL_SetError("GPU cannot sample D16 shadow maps");
    return true;
}
