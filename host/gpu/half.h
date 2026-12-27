#pragma once
#include <SDL3/SDL.h>

// A layer at half the scene's width and height for blended geometry. gpu.c draws into it.

#define HALF_COLOR SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
#define HALF_DEPTH SDL_GPU_TEXTUREFORMAT_D32_FLOAT

// Matches the @repr(C) struct of the same name in passes.blood.
typedef struct { Uint32 channel, linear; float near_plane, far_plane; } DepthSource;

// The depth of a multisampled scene, made from distances in its resolved second output.
typedef struct {
    DepthSource source; // near_plane is 0 until the caller names one.
    SDL_GPUTexture *depth;
    SDL_GPUSampler *nearest;
    SDL_GPUGraphicsPipeline *pipeline;
} SceneDistance;

// Keep the source. A false result sets SDL_GetError and leaves nothing behind.
bool distance_open(SceneDistance *s, SDL_GPUDevice *device, Uint32 width, Uint32 height);
void distance_close(SceneDistance *s, SDL_GPUDevice *device);
void distance_draw(const SceneDistance *s, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *second);

typedef struct {
    SDL_GPUTexture *color, *depth;
    SDL_GPUSampler *nearest;
    SDL_GPUGraphicsPipeline *reduce, *over;
    float edge;
} HalfLayer;

// Create the layer for a scene of width by height whose first output has this format. A false
// result sets SDL_GetError and leaves nothing behind.
bool half_open(HalfLayer *s, SDL_GPUDevice *device, Uint32 width, Uint32 height, SDL_GPUTextureFormat scene, float edge);
void half_close(HalfLayer *s, SDL_GPUDevice *device);
// Reduce the scene's depth and begin the pass that draws into the cleared layer. source is NULL
// for an exact depth, else each pixel averages samples.
SDL_GPURenderPass *half_begin(const HalfLayer *s, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene_depth,
                              const DepthSource *source);
// Blend the finished layer over the scene's first output.
void half_over(const HalfLayer *s, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene, SDL_GPUTexture *scene_depth,
               const DepthSource *source);
