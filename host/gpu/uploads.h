#pragma once
#include <SDL3/SDL.h>

// Ranges of one GPU buffer that wait for the next frame's copy pass, in call order.
typedef struct { Uint32 offset, bytes; } UploadRange;
typedef struct {
    Uint8 *data; // The new bytes of every range, back to back.
    Uint32 bytes, capacity;
    UploadRange *ranges;
    Uint32 count, room;
    SDL_GPUTransferBuffer *staging;
    Uint32 staging_bytes;
} Uploads;

// Copy one range. A false result sets SDL_GetError and changes nothing.
bool uploads_add(Uploads *s, Uint32 offset, const void *data, Uint32 bytes);
// Per frame: stage before acquiring a command buffer, copy inside its copy pass and clear once it
// is submitted, so that a failed frame can retry.
bool uploads_stage(Uploads *s, SDL_GPUDevice *device);
void uploads_copy(const Uploads *s, SDL_GPUCopyPass *pass, SDL_GPUBuffer *buffer);
void uploads_clear(Uploads *s);
void uploads_close(Uploads *s, SDL_GPUDevice *device);

// Create a buffer that never changes and release its staging storage.
SDL_GPUBuffer *fixed_buffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, const void *data, Uint32 bytes);
