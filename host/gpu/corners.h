#pragma once
#include <SDL3/SDL.h>

// The index list behind the vertex list: which vertex stands at each triangle corner.
// Without one, corner N is vertex N.
typedef struct {
    SDL_GPUBuffer *buffer; // NULL without a list.
    Uint32 *vertices;      // The same numbers, to check patches against.
    Uint32 count;
} Corners;

// Replace the list. A false result sets SDL_GetError and keeps the old one.
bool corners_open(Corners *s, SDL_GPUDevice *device, const Uint32 *vertices, size_t count, size_t vertex_count);
void corners_close(Corners *s, SDL_GPUDevice *device);
// The first vertex of a range whose corners name one vertex after the other, or UINT32_MAX.
Uint32 corners_run(const Corners *s, Uint32 first, Uint32 count);
