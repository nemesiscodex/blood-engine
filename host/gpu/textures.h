#pragma once
#include "layers.h"

// The extra textures of a surface session. gpu.c decides which passes bind them.

enum { SHAPE_2D, SHAPE_ARRAY, SHAPE_3D, SHAPE_CUBE, SHAPES };
// Every texture is visible to compute passes, the first SURFACE_TEXTURES also to fragment shaders.
enum { MAX_TEXTURES = 24, SURFACE_TEXTURES = 8 };
// Fragment sampler slots before the extra ones: three arrays and the shadow atlas, or the post inputs.
enum { FIRST_TEXTURE_SLOT = 4, FRAGMENT_SLOTS = FIRST_TEXTURE_SLOT + SURFACE_TEXTURES };

// Matches the @repr(C) struct of the same name in textures.blood.
typedef struct { ImageSize size; Uint32 layers, shape, format, levels, filter, wrap, written; } ExtraTexture;

typedef struct {
    ExtraTexture items[MAX_TEXTURES];
    SDL_GPUTextureSamplerBinding bindings[MAX_TEXTURES];
    bool *filled[MAX_TEXTURES]; // One flag per layer that Gpu.texture_layer takes.
    Uint32 empty[MAX_TEXTURES];
    Uint32 count;
    Staging staging;
} Textures;

// Every false result sets SDL_GetError and leaves the previous state in place.

// Create every texture. Those that compute passes write start as zeros, the others empty.
bool textures_open(Textures *s, SDL_GPUDevice *device, const ExtraTexture *items, size_t count);
void textures_close(Textures *s, SDL_GPUDevice *device);
bool textures_fill(Textures *s, SDL_GPUDevice *device, Uint32 texture, Uint32 layer, const Uint8 *data, size_t bytes);
// True when nothing is left to fill. Otherwise name the first empty layer.
bool textures_complete(const Textures *s);
void textures_trim(Textures *s, SDL_GPUDevice *device);
// Bind fragment slots 2 to 11. filler stands in for every slot without a texture.
void textures_bind(const Textures *s, SDL_GPURenderPass *pass, const SDL_GPUTextureSamplerBinding *filler);
