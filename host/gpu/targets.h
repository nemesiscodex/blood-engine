#pragma once
#include "layers.h"

// What the main pass draws into: formats, samples and their checks. gpu.c owns the textures.

// Matches the @repr(C) struct of the same name in gpu.blood.
typedef struct {
    Uint32 width, height;
    float r, g, b;
    Uint32 samples, post, shadow_size, uniform_vec4s, prefilter;
    Uint8 scene_format, second_format, prepass, shadow_format, upscale, fewer_copies;
    float scale, sharpness;
    Uint32 polish;
} Target;

// Matches the SHADOW constants in gpu.blood.
enum { SHADOW_R32F, SHADOW_D16 };

#define COLOR SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
// Between post and polish. The second pass would spread the steps of eight bits.
#define POSTED SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM
#define SCENE SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT

// Whether two passes bring the scene to the target size before post.
bool upscales(const Target *target);
// Size of the scene, its depth and the prefilter's input. Matches scene_size in targets.blood.
ImageSize scene_size(const Target *target);
SDL_GPUSampleCount sample_count(const Target *target);
// Format of fragment output 0 or 1. Without post there is one RGBA8 output.
SDL_GPUTextureFormat output_format(const Target *target, Uint32 output);

// Whether a channel of the second output is a float, wide enough for Gpu.depth_source.
bool output_holds_distance(const Target *target, Uint32 channel);

// Every false result sets SDL_GetError.

// Check the options that need no device. gpu.c has checked samples, post and shadow_size.
bool targets_valid(const Target *target);
// Check that the device can draw into, sample and multisample the chosen formats.
bool targets_supported(SDL_GPUDevice *device, const Target *target, SDL_GPUTextureFormat depth);
