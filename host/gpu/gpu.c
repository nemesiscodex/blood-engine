#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdio.h>

typedef struct { float x, y, z, r, g, b; } Vertex;
typedef struct { Uint32 width, height; float r, g, b; } Target;

// One session on the main thread. No borrowed Blood storage survives a call.
static struct {
    SDL_GPUDevice *device;
    SDL_Window *window;
    bool claimed;
    Target target;
    SDL_GPUTexture *color, *depth;
    SDL_GPUBuffer *vertices;
    Uint32 capacity, count;
    Uint32 keys, pressed;
    SDL_GPUGraphicsPipeline *pipeline[2];
    SDL_GPUTransferBuffer *upload, *download;
} gpu;

void gpu_close(void) {
    if (!gpu.device) return;
    SDL_GPUDevice *dev = gpu.device;
    if (gpu.claimed) SDL_ReleaseWindowFromGPUDevice(dev, gpu.window);
    if (gpu.window) SDL_DestroyWindow(gpu.window);
    if (gpu.upload) SDL_ReleaseGPUTransferBuffer(dev, gpu.upload);
    if (gpu.download) SDL_ReleaseGPUTransferBuffer(dev, gpu.download);
    if (gpu.vertices) SDL_ReleaseGPUBuffer(dev, gpu.vertices);
    if (gpu.color) SDL_ReleaseGPUTexture(dev, gpu.color);
    if (gpu.depth) SDL_ReleaseGPUTexture(dev, gpu.depth);
    for (int i = 0; i < 2; ++i)
        if (gpu.pipeline[i]) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.pipeline[i]);
    SDL_DestroyGPUDevice(dev);
    SDL_zero(gpu);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static SDL_GPUShader *shader(SDL_GPUShaderStage stage) {
    bool metal = SDL_GetGPUShaderFormats(gpu.device) & SDL_GPU_SHADERFORMAT_MSL;
    bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    const char *filename = metal ? "solid.metal" : vertex ? "solid.vert.spv" : "solid.frag.spv";
    const char *base = SDL_GetBasePath();
    char *path = NULL;
    if (!base || SDL_asprintf(&path, "%s%s", base, filename) < 0) return NULL;
    size_t size;
    Uint8 *code = SDL_LoadFile(path, &size);
    SDL_free(path);
    if (!code) return NULL;
    SDL_GPUShader *result = SDL_CreateGPUShader(gpu.device, &(SDL_GPUShaderCreateInfo){
        .code = code, .code_size = size, .stage = stage,
        .format = metal ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV,
        .entrypoint = metal ? (vertex ? "solid_vertex" : "solid_fragment") : "main",
    });
    SDL_free(code);
    return result;
}

#define COLOR SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
#define DEPTH SDL_GPU_TEXTUREFORMAT_D16_UNORM

static bool pipelines(void) {
    SDL_GPUShader *vs = shader(SDL_GPU_SHADERSTAGE_VERTEX);
    if (!vs) return false;
    SDL_GPUShader *fs = shader(SDL_GPU_SHADERSTAGE_FRAGMENT);
    if (fs) {
        SDL_GPUVertexAttribute attributes[] = {
            { .location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3 },
            { .location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(Vertex, r) },
        };
        SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs, .fragment_shader = fs,
            .vertex_input_state = {
                .vertex_buffer_descriptions = &(SDL_GPUVertexBufferDescription){ .pitch = sizeof(Vertex) },
                .num_vertex_buffers = 1, .vertex_attributes = attributes, .num_vertex_attributes = 2,
            },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = {
                .cull_mode = SDL_GPU_CULLMODE_BACK, .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
                .enable_depth_clip = true,
            },
            .target_info = {
                .color_target_descriptions = &(SDL_GPUColorTargetDescription){ .format = COLOR },
                .num_color_targets = 1, .depth_stencil_format = DEPTH, .has_depth_stencil_target = true,
            },
        };
        for (int i = 0; i < 2; ++i) {
            info.depth_stencil_state = (SDL_GPUDepthStencilState){
                .enable_depth_test = i, .enable_depth_write = i, .compare_op = SDL_GPU_COMPAREOP_LESS,
            };
            gpu.pipeline[i] = SDL_CreateGPUGraphicsPipeline(gpu.device, &info);
            if (!gpu.pipeline[i]) break;
        }
        SDL_ReleaseGPUShader(gpu.device, fs);
    }
    SDL_ReleaseGPUShader(gpu.device, vs);
    return gpu.pipeline[1] != NULL;
}

static bool error(const char *where) {
    fprintf(stderr, "GPU %s: %s\n", where, SDL_GetError());
    return false;
}

bool gpu_update(const Vertex *vertices, size_t count) {
    if (!gpu.device || !vertices || !count || count % 3 || count > gpu.capacity)
        return SDL_SetError("invalid GPU session or vertex list");
    Uint32 bytes = (Uint32)(count * sizeof(Vertex));
    // Both buffers can still be in use by an earlier submission. Cycle both
    // and draw only the freshly written prefix of the new backing storage.
    void *p = SDL_MapGPUTransferBuffer(gpu.device, gpu.upload, true);
    if (!p) return error("map upload");
    SDL_memcpy(p, vertices, bytes);
    SDL_UnmapGPUTransferBuffer(gpu.device, gpu.upload);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("upload command buffer");
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = gpu.upload },
        &(SDL_GPUBufferRegion){ .buffer = gpu.vertices, .size = bytes }, true);
    SDL_EndGPUCopyPass(pass);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        gpu.count = 0;
        return error("upload");
    }
    gpu.count = (Uint32)count;
    return true;
}

bool gpu_reserve(Uint64 capacity, const Target *target, bool window) {
    if (gpu.device || !target || capacity < 3 || capacity > UINT32_MAX / sizeof(Vertex))
        return SDL_SetError("invalid GPU session or capacity");
    Uint32 w = target->width, h = target->height;
    if (!w || !h || w > UINT32_MAX / 4 / h)
        return SDL_SetError("invalid GPU target dimensions");
#ifdef SDL_PLATFORM_LINUX
    if (!window) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        error("init");
        return false;
    }
#ifdef SDL_PLATFORM_MACOS
    SDL_GPUShaderFormat format = SDL_GPU_SHADERFORMAT_MSL;
#else
    SDL_GPUShaderFormat format = SDL_GPU_SHADERFORMAT_SPIRV;
#endif
    gpu.device = SDL_CreateGPUDevice(format, false, NULL);
    if (!gpu.device) {
        error("device");
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return false;
    }
    gpu.target = *target;
    gpu.capacity = (Uint32)capacity;
    if (window) {
        gpu.window = SDL_CreateWindow("Blood Engine", w, h, 0);
        if (!gpu.window || !SDL_ClaimWindowForGPUDevice(gpu.device, gpu.window)) goto fail;
        gpu.claimed = true;
    } else {
        gpu.download = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = w * h * 4,
        });
        if (!gpu.download) goto fail;
    }
    SDL_GPUTextureCreateInfo texture = {
        .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1,
        .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    };
    gpu.color = SDL_CreateGPUTexture(gpu.device, &texture);
    if (!gpu.color) goto fail;
    texture.format = DEPTH;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    gpu.depth = SDL_CreateGPUTexture(gpu.device, &texture);
    if (!gpu.depth || !pipelines()) goto fail;
    Uint32 bytes = (Uint32)(capacity * sizeof(Vertex));
    gpu.vertices = SDL_CreateGPUBuffer(gpu.device, &(SDL_GPUBufferCreateInfo){
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes,
    });
    if (!gpu.vertices) goto fail;
    gpu.upload = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
    });
    if (!gpu.upload) goto fail;
    return true;
fail:
    error("open");
    gpu_close();
    return false;
}

bool gpu_open(const Vertex *vertices, size_t count, const Target *target, bool window) {
    if (!vertices || count % 3) return SDL_SetError("invalid vertex list");
    if (!gpu_reserve(count, target, window)) return false;
    if (gpu_update(vertices, count)) return true;
    gpu_close();
    return false;
}

// Physical keys in gpu.blood mask order. Either Shift sets the same bit.
static const struct { SDL_Scancode code; Uint32 mask; } keys[] = {
    { SDL_SCANCODE_LEFT, 1 }, { SDL_SCANCODE_RIGHT, 2 },
    { SDL_SCANCODE_UP, 4 }, { SDL_SCANCODE_DOWN, 8 },
    { SDL_SCANCODE_W, 16 }, { SDL_SCANCODE_A, 32 },
    { SDL_SCANCODE_S, 64 }, { SDL_SCANCODE_D, 128 },
    { SDL_SCANCODE_SPACE, 256 }, { SDL_SCANCODE_ESCAPE, 512 },
    { SDL_SCANCODE_RETURN, 1024 }, { SDL_SCANCODE_LSHIFT, 2048 },
    { SDL_SCANCODE_RSHIFT, 2048 }, { SDL_SCANCODE_R, 4096 },
    { SDL_SCANCODE_F, 8192 }, { SDL_SCANCODE_C, 16384 }, { SDL_SCANCODE_E, 32768 },
};

Uint32 gpu_keys(void) { return gpu.keys; }
Uint32 gpu_pressed(void) { return gpu.pressed; }

Uint8 gpu_poll(void) {
    if (!gpu.window) return 0;
    gpu.pressed = 0;
    SDL_Event e;
    bool close = false, toggle = false;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) close = true;
        if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) continue;
        for (size_t i = 0; i < SDL_arraysize(keys); ++i)
            if (keys[i].code == e.key.scancode) gpu.pressed |= keys[i].mask;
        if (e.key.key == SDLK_ESCAPE) close = true;
        if (e.key.key == SDLK_SPACE) toggle = !toggle;
    }
    const bool *held = SDL_GetKeyboardState(NULL);
    gpu.keys = 0;
    for (size_t i = 0; i < SDL_arraysize(keys); ++i)
        if (held[keys[i].code]) gpu.keys |= keys[i].mask;
    return close ? 1 : toggle ? 2 : 0;
}

static bool readback(SDL_GPUCommandBuffer *cmd, Uint8 *rgb) {
    Uint32 w = gpu.target.width, h = gpu.target.height;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(copy,
        &(SDL_GPUTextureRegion){ .texture = gpu.color, .w = w, .h = h, .d = 1 },
        &(SDL_GPUTextureTransferInfo){ .transfer_buffer = gpu.download });
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return error("submit");
    bool done = SDL_WaitForGPUFences(gpu.device, true, &fence, 1);
    SDL_ReleaseGPUFence(gpu.device, fence);
    if (!done) return error("wait");
    const Uint8 *rgba = SDL_MapGPUTransferBuffer(gpu.device, gpu.download, false);
    if (!rgba) return error("download");
    for (Uint32 i = 0; i < w * h; ++i) SDL_memcpy(rgb + 3*i, rgba + 4*i, 3);
    SDL_UnmapGPUTransferBuffer(gpu.device, gpu.download);
    return true;
}

bool gpu_frame(bool depth, Uint8 *rgb, size_t len) {
    Target t = gpu.target;
    if (!gpu.count || (len && !rgb) || len != (gpu.window ? 0 : t.width * t.height * 3))
        return SDL_SetError("invalid GPU session or RGB buffer size");
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("command buffer");
    SDL_GPUTexture *swap = NULL;
    Uint32 w, h;
    if (gpu.window) {
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, gpu.window, &swap, &w, &h)) {
            error("swapchain");
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        if (!swap) {
            SDL_Delay(16);
            return SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    SDL_GPUColorTargetInfo color = {
        .texture = gpu.color, .clear_color = { t.r, t.g, t.b, 1 },
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPUDepthStencilTargetInfo z = {
        .texture = gpu.depth, .clear_depth = 1,
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &color, 1, &z);
    SDL_BindGPUGraphicsPipeline(pass, gpu.pipeline[depth]);
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = gpu.vertices }, 1);
    SDL_DrawGPUPrimitives(pass, gpu.count, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    if (!gpu.window) return readback(cmd, rgb);
    SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
        .source = { .texture = gpu.color, .w = t.width, .h = t.height },
        .destination = { .texture = swap, .w = w, .h = h },
        .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR,
    });
    return SDL_SubmitGPUCommandBuffer(cmd) || error("present");
}
