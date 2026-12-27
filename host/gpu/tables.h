#pragma once
#include <SDL3/SDL.h>

// Read-only storage buffers of a surface session. gpu.c decides which passes bind them.

enum { MAX_TABLES = 4, MAX_TABLE_VALUES = 1 << 25 };

typedef struct {
    SDL_GPUBuffer *buffers[MAX_TABLES];
    Uint32 values[MAX_TABLES]; // Length in 32-bit values.
    Uint32 count;
    SDL_GPUTransferBuffer *staging;
    Uint32 staging_bytes;
} Tables;

// Every false result sets SDL_GetError and leaves the previous state in place.

// Create one buffer of zeros per length.
bool tables_open(Tables *s, SDL_GPUDevice *device, const Uint32 *values, size_t count);
void tables_close(Tables *s, SDL_GPUDevice *device);
// Replace 32-bit values from first on, after earlier submissions and before later ones.
bool tables_patch(Tables *s, SDL_GPUDevice *device, Uint32 table, Uint32 first, const void *values, size_t count);
