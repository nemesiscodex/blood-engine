#pragma once
#include <SDL3/SDL.h>

// Texture arrays that a session fills one layer at a time. gpu.c owns the textures and
// samplers. This part checks descriptions and layers, stages the bytes and tracks what is empty.

enum { MAX_ARRAYS = 3, MAX_LAYERS = 128, MAX_SIDE = 16384 };

typedef struct { Uint32 width, height; } ImageSize;
// Matches the @repr(C) struct of the same name in gpu.blood.
typedef struct { ImageSize size; Uint32 layers, format, levels; } TextureArray;

// Uploads that can be in flight. This bounds staging memory to three of the largest layers.
enum { LAYER_STAGES = 3 };
typedef struct { SDL_GPUTransferBuffer *buffer; SDL_GPUFence *fence; } LayerStage;

typedef struct {
    TextureArray arrays[MAX_ARRAYS];
    SDL_GPUTexture *textures[MAX_ARRAYS]; // Borrowed from the session.
    Uint32 count, empty[MAX_ARRAYS];      // Layers still empty in each array.
    bool filled[MAX_ARRAYS][MAX_LAYERS];
    LayerStage stages[LAYER_STAGES];
    Uint32 stage;
} Layers;

// Length of a full mip chain down to 1x1.
Uint32 mip_levels(Uint32 width, Uint32 height);

// Every false result sets SDL_GetError and changes nothing.

// Check a session's descriptions without a device.
bool layers_valid(const TextureArray *arrays, size_t count);
// Check that the device can sample every described format.
bool layers_supported(SDL_GPUDevice *device, const TextureArray *arrays, Uint32 count);
SDL_GPUTextureCreateInfo layers_info(const TextureArray *array);
// Start with every layer empty. After a false result, call layers_close.
bool layers_open(Layers *s, SDL_GPUDevice *device, const TextureArray *arrays, Uint32 count,
                 SDL_GPUTexture *const textures[]);
// Wait for uploads in flight and free the staging memory.
void layers_close(Layers *s, SDL_GPUDevice *device);
bool layers_fill(Layers *s, SDL_GPUDevice *device, Uint32 array, Uint32 layer, const Uint8 *data, size_t bytes);
// Free the staging memory that the GPU has finished with. Call it once no layer is empty.
void layers_trim(Layers *s, SDL_GPUDevice *device);
// True when no layer is empty. Otherwise name the first empty one.
bool layers_complete(const Layers *s);
