#pragma once
#include <SDL3/SDL.h>

// Meshes, placed instances and joints for one session. gpu.c owns shaders, pipelines and passes.

enum { SURFACE_FLOATS = 16, SHADOW_FACES = 6 };
enum { JOINT_FLOATS = 12, MAX_JOINTS = 256, MAX_RECORDS = 1 << 20 };

// surface.frag, then surface_1.frag and up. Matches FRAGMENT_SHADERS in gpu.blood.
enum { FRAGMENTS = 128 };

// These four match the @repr(C) structs of the same names in gpu.blood.
typedef struct { Uint32 first_index, index_count, first_vertex, vertex_count, joints, cull_back, premultiplied, shader; } Mesh;
typedef struct { Uint8 joints[4]; Uint16 weights[4]; } Skin;
typedef struct { float transform[12], values[4]; Uint32 mesh, first_joint; } Instance;
typedef struct { Uint32 instance, faces; } InstanceCaster;

// One indexed draw: consecutive entries of the order stream that share a mesh.
typedef struct { Uint32 mesh, first, count; } Batch;

// The premultiplied field of meshes and spans. BLEND_HALF draws into the half-size layer.
enum { BLEND_NONE, BLEND_FULL, BLEND_HALF, BLENDS };

// The main pass draws its opaque list, then the rest. The half-size layer and the shadow faces follow.
enum { DRAW_OPAQUE, DRAW_BLENDED, DRAW_HALF, DRAW_FACES, DRAW_LISTS = DRAW_FACES + SHADOW_FACES };

// A CPU copy and its GPU buffer. The next frame uploads the changed bytes [from, to).
typedef struct {
    SDL_GPUBuffer *buffer;
    SDL_GPUTransferBuffer *staging;
    Uint8 *data;
    Uint32 bytes, from, to;
} Stream;

typedef struct {
    SDL_GPUBuffer *vertices, *indices, *skins;
    Mesh *meshes;
    Uint32 mesh_count, capacity, count, joint_capacity;
    Stream instances, joints, order;
    Uint32 *visible, visible_count;
    InstanceCaster *casters;
    Uint32 caster_count;
    Uint32 *seen, stamp; // Finds a repeated instance without clearing the array per call.
    Batch *batches;
    Uint32 batch_end[DRAW_LISTS];
    bool shadows, regroup;
} Instances;

typedef struct {
    const Mesh *meshes; size_t mesh_count;
    const float *vertices; size_t floats;
    const Uint32 *indices; size_t index_count;
    const Skin *skins; size_t skin_count;
    Uint32 instances, joints;
} Geometry;

// Every false result sets SDL_GetError and leaves the previous state in place.
bool instances_open(Instances *s, SDL_GPUDevice *device, const Geometry *geometry, bool shadows);
void instances_close(Instances *s, SDL_GPUDevice *device);
bool instances_replace(Instances *s, const Instance *values, size_t count);
bool instances_patch(Instances *s, Uint32 first, const Instance *values, size_t count);
bool instances_joints(Instances *s, Uint32 first, const float *matrices, size_t floats);
bool instances_select(Instances *s, const Uint32 *visible, size_t count);
bool instances_cast(Instances *s, const InstanceCaster *casters, size_t count);

// Per frame: stage before acquiring a command buffer, copy before the first pass that draws,
// beginning *pass if it is still NULL and there is something to copy, and mark submitted only on success so that a failed frame can retry its uploads.
bool instances_stage(Instances *s, SDL_GPUDevice *device);
void instances_copy(const Instances *s, SDL_GPUCommandBuffer *cmd, SDL_GPUCopyPass **pass);
void instances_submitted(Instances *s);
