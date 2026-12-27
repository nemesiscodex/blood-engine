#pragma once
#include <SDL3/SDL.h>

// Staging memory for texture uploads that arrive one piece at a time. At most three uploads are
// in flight, so it never holds more than three of the largest piece.

enum { STAGES = 3 };
typedef struct { SDL_GPUTransferBuffer *buffer; SDL_GPUFence *fence; } Stage;
typedef struct { Stage stages[STAGES]; Uint32 next, bytes; } Staging;

// Reserve all three. bytes is the largest piece. After a false result, call staging_close.
bool staging_open(Staging *s, SDL_GPUDevice *device, Uint32 bytes);
// Wait for the oldest upload if all are in flight, then map its memory. Unmap *buffer after writing.
void *staging_map(Staging *s, SDL_GPUDevice *device, SDL_GPUTransferBuffer **buffer);
// Submit the copy commands that read the buffer mapped last.
bool staging_submit(Staging *s, SDL_GPUCommandBuffer *cmd);
// Free what the GPU has finished with. A later staging_map allocates again.
void staging_trim(Staging *s, SDL_GPUDevice *device);
// Wait for uploads in flight and free everything.
void staging_close(Staging *s, SDL_GPUDevice *device);
