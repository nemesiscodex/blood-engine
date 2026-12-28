#include "corners.h"
#include "uploads.h"

bool corners_open(Corners *s, SDL_GPUDevice *device, const Uint32 *vertices, size_t count, size_t vertex_count) {
    if (!vertices || !count || count % 3 || count > UINT32_MAX / sizeof(Uint32))
        return SDL_SetError("a corner list needs whole triangles, not %zu corners", count);
    for (size_t i = 0; i < count; ++i)
        if (vertices[i] >= vertex_count)
            return SDL_SetError("corner %zu is vertex %u, but the list has %zu vertices", i, vertices[i], vertex_count);
    Uint32 bytes = (Uint32)(count * sizeof(Uint32));
    Corners next = { .vertices = SDL_malloc(bytes), .count = (Uint32)count };
    if (!next.vertices) return SDL_OutOfMemory();
    SDL_memcpy(next.vertices, vertices, bytes);
    next.buffer = fixed_buffer(device, SDL_GPU_BUFFERUSAGE_INDEX, vertices, bytes);
    if (!next.buffer) {
        SDL_free(next.vertices);
        return false;
    }
    corners_close(s, device);
    *s = next;
    return true;
}

void corners_close(Corners *s, SDL_GPUDevice *device) {
    // SDL defers this release until earlier submissions finish.
    if (s->buffer) SDL_ReleaseGPUBuffer(device, s->buffer);
    SDL_free(s->vertices);
    SDL_zerop(s);
}

Uint32 corners_run(const Corners *s, Uint32 first, Uint32 count) {
    if (!s->buffer) return first;
    for (Uint32 i = 1; i < count; ++i)
        if (s->vertices[first + i] != s->vertices[first] + i) return UINT32_MAX;
    return s->vertices[first];
}
