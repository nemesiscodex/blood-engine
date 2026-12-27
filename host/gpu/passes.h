#pragma once
#include "tables.h"
#include "textures.h"

// Compute passes of a surface session, in the order they were added. gpu.c runs one group before
// the main pass and one after it.

enum { MAX_PASSES = 32, MAX_PASS_INPUTS = 8, MAX_PASS_OUTPUTS = 8, MAX_PASS_VEC4S = 64 };
enum { MAX_GROUPS = 65535, MAX_GROUP_THREADS = 1024 };
// Inputs that are not extra textures. These match the constants in passes.blood.
enum { SCENE_COLOR = 100, SCENE_SECOND, SCENE_DEPTH, SHADOW_ATLAS, SCENE_INPUTS };

// These match the @repr(C) structs of the same names in passes.blood.
typedef struct { Uint32 groups[3], group_size[3], after, every_frame, vec4s, tables; } Pass;
typedef struct { Uint32 texture, level; } Output;

typedef struct {
    Pass info;
    SDL_GPUComputePipeline *pipeline;
    Uint32 inputs[MAX_PASS_INPUTS], input_count, output_count;
    SDL_GPUStorageTextureReadWriteBinding outputs[MAX_PASS_OUTPUTS];
    float values[MAX_PASS_VEC4S * 4];
    bool wanted; // Run with the next frame.
} ComputePass;

typedef struct {
    ComputePass items[MAX_PASSES];
    Uint32 count;
    SDL_GPUSampler *linear, *nearest; // Both clamp to the edge.
} Passes;

// What a frame offers to its passes. scene is indexed by input number from SCENE_COLOR on. An
// empty entry does not exist in this session.
typedef struct {
    SDL_GPUTexture *scene[SCENE_INPUTS - SCENE_COLOR];
    const Textures *textures;
    const Tables *tables;
    const float *params;
    Uint32 params_bytes;
} PassInputs;

// Every false result sets SDL_GetError and leaves the previous state in place.

bool passes_add(Passes *s, SDL_GPUDevice *device, const char *name, const Pass *pass, const PassInputs *available,
                const Uint32 *inputs, size_t input_count, const Output *outputs, size_t output_count);
void passes_close(Passes *s, SDL_GPUDevice *device);
bool passes_params(Passes *s, Uint32 pass, const float *values, size_t count);
bool passes_want(Passes *s, Uint32 pass);
// Whether a wanted pass reads this input.
bool passes_read(const Passes *s, Uint32 input);
// Record every wanted pass of one group outside of any other pass.
void passes_run(const Passes *s, SDL_GPUCommandBuffer *cmd, bool after, const PassInputs *inputs);
// Forget the requests once a frame has carried them out.
void passes_submitted(Passes *s);
