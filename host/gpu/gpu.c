#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdio.h>

typedef struct { float x, y, z, r, g, b; } Vertex;
typedef struct { Uint32 width, height; float r, g, b; Uint32 samples, post; } Target;
typedef struct { Uint32 width, height; } ImageSize;
typedef struct { Uint32 first, count, cull_back; } Span;
enum { SURFACE_FLOATS = 16 };

// One session on the main thread. No borrowed Blood storage survives a call.
static struct {
    SDL_GPUDevice *device;
    SDL_Window *window;
    bool claimed;
    Target target;
    SDL_GPUTexture *color, *msaa[2], *depth;
    SDL_GPUBuffer *vertices;
    Uint32 capacity, count;
    Uint32 keys, pressed;
    float dx, dy;
    SDL_GPUGraphicsPipeline *pipeline[2], *culled[2];
    SDL_GPUTransferBuffer *upload, *download, *patch;
    Uint32 patch_bytes;
    bool surface, use_spans;
    Span *spans;
    size_t span_count, span_capacity;
    SDL_GPUTextureSamplerBinding images[2];
    // Single-sample surface outputs and the pass that combines them into color.
    SDL_GPUTextureSamplerBinding scene[2];
    SDL_GPUGraphicsPipeline *post;
    float params[32];
} gpu;

void gpu_close(void) {
    if (!gpu.device) return;
    SDL_GPUDevice *dev = gpu.device;
    if (gpu.window && SDL_GetWindowRelativeMouseMode(gpu.window))
        SDL_SetWindowRelativeMouseMode(gpu.window, false);
    if (gpu.claimed) SDL_ReleaseWindowFromGPUDevice(dev, gpu.window);
    if (gpu.window) SDL_DestroyWindow(gpu.window);
    if (gpu.upload) SDL_ReleaseGPUTransferBuffer(dev, gpu.upload);
    if (gpu.download) SDL_ReleaseGPUTransferBuffer(dev, gpu.download);
    if (gpu.patch) SDL_ReleaseGPUTransferBuffer(dev, gpu.patch);
    if (gpu.vertices) SDL_ReleaseGPUBuffer(dev, gpu.vertices);
    SDL_free(gpu.spans);
    if (gpu.color) SDL_ReleaseGPUTexture(dev, gpu.color);
    if (gpu.depth) SDL_ReleaseGPUTexture(dev, gpu.depth);
    // Each pair of bindings shares one sampler.
    if (gpu.images[0].sampler) SDL_ReleaseGPUSampler(dev, gpu.images[0].sampler);
    if (gpu.scene[0].sampler) SDL_ReleaseGPUSampler(dev, gpu.scene[0].sampler);
    if (gpu.post) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.post);
    for (int i = 0; i < 2; ++i) {
        if (gpu.images[i].texture) SDL_ReleaseGPUTexture(dev, gpu.images[i].texture);
        if (gpu.scene[i].texture) SDL_ReleaseGPUTexture(dev, gpu.scene[i].texture);
        if (gpu.msaa[i]) SDL_ReleaseGPUTexture(dev, gpu.msaa[i]);
        if (gpu.pipeline[i]) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.pipeline[i]);
        if (gpu.culled[i]) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.culled[i]);
    }
    SDL_DestroyGPUDevice(dev);
    SDL_zero(gpu);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static SDL_GPUShader *shader(SDL_GPUShaderStage stage, bool post) {
    bool metal = SDL_GetGPUShaderFormats(gpu.device) & SDL_GPU_SHADERFORMAT_MSL;
    bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    const char *filename, *entry = "main";
    if (metal) {
        filename = post ? (vertex ? "post.vert.metal" : "post.frag.metal")
            : gpu.surface ? (vertex ? "surface.vert.metal" : "surface.frag.metal") : "solid.metal";
        entry = gpu.surface ? "main0" : (vertex ? "solid_vertex" : "solid_fragment");
    } else {
        filename = post ? (vertex ? "post.vert.spv" : "post.frag.spv")
            : gpu.surface ? (vertex ? "surface.vert.spv" : "surface.frag.spv")
                          : (vertex ? "solid.vert.spv" : "solid.frag.spv");
    }
    const char *base = SDL_GetBasePath();
    char *path = NULL;
    if (!base || SDL_asprintf(&path, "%s%s", base, filename) < 0) return NULL;
    size_t size;
    Uint8 *code = SDL_LoadFile(path, &size);
    SDL_free(path);
    if (!code) return NULL;
    // SPIR-V starts with a five-word header. Check size and magic before passing it to the driver.
    if (!size || (!metal && (size < 20 || size % 4 || SDL_memcmp(code, "\x03\x02\x23\x07", 4)))) {
        SDL_SetError("invalid shader: %s", filename);
        SDL_free(code);
        return NULL;
    }
    SDL_GPUShader *result = SDL_CreateGPUShader(gpu.device, &(SDL_GPUShaderCreateInfo){
        .code = code, .code_size = size, .stage = stage,
        .format = metal ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV,
        .entrypoint = entry, .num_uniform_buffers = gpu.surface && !(post && vertex) ? 1 : 0,
        .num_samplers = gpu.surface && !vertex ? 2 : 0,
    });
    SDL_free(code);
    return result;
}

#define COLOR SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
#define SCENE SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
#define DEPTH SDL_GPU_TEXTUREFORMAT_D16_UNORM

static bool pipelines(Uint32 stride, SDL_GPUSampleCount samples, SDL_GPUCullMode cull) {
    SDL_GPUShader *vs = shader(SDL_GPU_SHADERSTAGE_VERTEX, false);
    if (!vs) return false;
    SDL_GPUShader *fs = shader(SDL_GPU_SHADERSTAGE_FRAGMENT, false);
    if (fs) {
        Uint32 count = gpu.surface ? 4 : 2;
        Uint32 step = gpu.surface ? 4 * sizeof(float) : offsetof(Vertex, r);
        SDL_GPUVertexAttribute attributes[4];
        for (Uint32 i = 0; i < count; ++i)
            attributes[i] = (SDL_GPUVertexAttribute){
                .location = i, .offset = i * step,
                .format = gpu.surface ? SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4 : SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
            };
        SDL_GPUTextureFormat format = gpu.target.post ? SCENE : COLOR;
        SDL_GPUColorTargetDescription outputs[2] = { { .format = format }, { .format = format } };
        SDL_GPUGraphicsPipelineCreateInfo info = {
            .vertex_shader = vs, .fragment_shader = fs,
            .vertex_input_state = {
                .vertex_buffer_descriptions = &(SDL_GPUVertexBufferDescription){ .pitch = stride },
                .num_vertex_buffers = 1, .vertex_attributes = attributes, .num_vertex_attributes = count,
            },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .multisample_state = { .sample_count = samples },
            .rasterizer_state = {
                .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
                .enable_depth_clip = true,
            },
            .target_info = {
                .color_target_descriptions = outputs, .num_color_targets = gpu.target.post ? 2 : 1,
                .depth_stencil_format = DEPTH, .has_depth_stencil_target = true,
            },
        };
        for (int i = 0; i < 2; ++i) {
            info.depth_stencil_state = (SDL_GPUDepthStencilState){
                .enable_depth_test = i, .enable_depth_write = i, .compare_op = SDL_GPU_COMPAREOP_LESS,
            };
            info.rasterizer_state.cull_mode = cull;
            gpu.pipeline[i] = SDL_CreateGPUGraphicsPipeline(gpu.device, &info);
            if (!gpu.pipeline[i]) break;
            if (cull == SDL_GPU_CULLMODE_NONE) {
                info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
                gpu.culled[i] = SDL_CreateGPUGraphicsPipeline(gpu.device, &info);
                if (!gpu.culled[i]) break;
            }
        }
        SDL_ReleaseGPUShader(gpu.device, fs);
    }
    SDL_ReleaseGPUShader(gpu.device, vs);
    return gpu.pipeline[1] && (cull != SDL_GPU_CULLMODE_NONE || gpu.culled[1]);
}

static bool post_pipeline(void) {
    SDL_GPUShader *vs = shader(SDL_GPU_SHADERSTAGE_VERTEX, true);
    if (!vs) return false;
    SDL_GPUShader *fs = shader(SDL_GPU_SHADERSTAGE_FRAGMENT, true);
    if (fs) {
        gpu.post = SDL_CreateGPUGraphicsPipeline(gpu.device, &(SDL_GPUGraphicsPipelineCreateInfo){
            .vertex_shader = vs, .fragment_shader = fs,
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .enable_depth_clip = true },
            .target_info = {
                .color_target_descriptions = &(SDL_GPUColorTargetDescription){ .format = COLOR },
                .num_color_targets = 1,
            },
        });
        SDL_ReleaseGPUShader(gpu.device, fs);
    }
    SDL_ReleaseGPUShader(gpu.device, vs);
    return gpu.post != NULL;
}

static bool error(const char *where) {
    fprintf(stderr, "GPU %s: %s\n", where, SDL_GetError());
    return false;
}

static Uint32 vertex_size(bool surface) {
    return surface ? SURFACE_FLOATS * sizeof(float) : sizeof(Vertex);
}

// Copy bytes into the vertex buffer. Earlier submissions can still read the staging
// buffer, so always cycle it. Cycling the vertex buffer discards its contents.
static bool copy_vertices(SDL_GPUTransferBuffer *staging, const void *data, Uint32 offset, Uint32 bytes, bool cycle) {
    void *p = SDL_MapGPUTransferBuffer(gpu.device, staging, true);
    if (!p) return error("map upload");
    SDL_memcpy(p, data, bytes);
    SDL_UnmapGPUTransferBuffer(gpu.device, staging);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("upload command buffer");
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = staging },
        &(SDL_GPUBufferRegion){ .buffer = gpu.vertices, .offset = offset, .size = bytes }, cycle);
    SDL_EndGPUCopyPass(pass);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        if (cycle) gpu.count = 0;
        return error("upload");
    }
    return true;
}

static bool upload(const void *vertices, size_t count, bool surface) {
    if (!gpu.device || gpu.surface != surface || !vertices || !count || count % 3 || count > gpu.capacity)
        return SDL_SetError("invalid GPU session or vertex list");
    // Cycle and draw only the freshly written prefix of the new backing storage.
    if (!copy_vertices(gpu.upload, vertices, 0, (Uint32)count * vertex_size(surface), true)) return false;
    gpu.count = (Uint32)count;
    gpu.use_spans = false;
    return true;
}

bool gpu_update(const Vertex *vertices, size_t count) {
    return upload(vertices, count, false);
}

bool gpu_upload(const float *data, size_t count) {
    if (count % SURFACE_FLOATS) return SDL_SetError("incomplete surface vertex");
    return upload(data, count / SURFACE_FLOATS, true);
}

bool gpu_patch(Uint32 first, const float *data, size_t count) {
    if (!gpu.surface || !data || !count || count % (3 * SURFACE_FLOATS) || first % 3 ||
        first > gpu.count || count / SURFACE_FLOATS > gpu.count - first)
        return SDL_SetError("invalid surface session or vertex patch");
    Uint32 stride = vertex_size(true);
    Uint32 bytes = (Uint32)(count / SURFACE_FLOATS) * stride;
    if (bytes > gpu.patch_bytes) {
        // Keep this apart from upload, which would cycle storage for the whole capacity.
        Uint32 size = (Uint32)SDL_min((Uint64)gpu.patch_bytes * 2, (Uint64)gpu.capacity * stride);
        size = SDL_max(size, bytes);
        SDL_GPUTransferBuffer *patch = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size,
        });
        if (!patch) return error("patch buffer");
        // SDL defers this release until earlier submissions finish.
        if (gpu.patch) SDL_ReleaseGPUTransferBuffer(gpu.device, gpu.patch);
        gpu.patch = patch;
        gpu.patch_bytes = size;
    }
    // Overwrite in place to keep the other vertices. SDL orders the GPU copy after the
    // vertex reads of earlier frames and before those of later ones.
    return copy_vertices(gpu.patch, data, first * stride, bytes, false);
}

bool gpu_spans(const Span *visible, size_t count) {
    if (!gpu.surface || !gpu.count || (count && !visible) || count > gpu.count / 3)
        return SDL_SetError("invalid surface session or span count");
    Uint32 end = 0;
    for (size_t i = 0; i < count; ++i) {
        Span s = visible[i];
        if (s.cull_back > 1 || s.first < end || s.first % 3 || !s.count || s.count % 3 ||
            s.first > gpu.count || s.count > gpu.count - s.first)
            return SDL_SetError("invalid surface span at index %zu", i);
        end = s.first + s.count;
    }
    if (count > gpu.span_capacity) {
        // At most one span per triangle in a u32-sized vertex buffer.
        size_t capacity = SDL_min(count * 2, gpu.capacity / 3);
        Span *spans = SDL_realloc(gpu.spans, capacity * sizeof(Span));
        if (!spans) return SDL_OutOfMemory();
        gpu.spans = spans;
        gpu.span_capacity = capacity;
    }
    if (count) SDL_memcpy(gpu.spans, visible, count * sizeof(Span));
    gpu.span_count = count;
    gpu.use_spans = true;
    return true;
}

bool gpu_params(const float *values, size_t count) {
    if (!gpu.surface || !values || count != SDL_arraysize(gpu.params))
        return SDL_SetError("invalid surface session or parameter count");
    SDL_memcpy(gpu.params, values, sizeof(gpu.params));
    return true;
}

static bool ensure_download(void) {
    if (!gpu.download) {
        gpu.download = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = gpu.target.width * gpu.target.height * 4,
        });
    }
    return gpu.download != NULL;
}

static bool reserve(Uint64 capacity, const Target *target, bool window, bool surface, SDL_GPUCullMode cull) {
    Uint32 stride = vertex_size(surface);
    if (gpu.device || !target || capacity < 3 || capacity > UINT32_MAX / stride)
        return SDL_SetError("invalid GPU session or capacity");
    Uint32 w = target->width, h = target->height;
    if (!w || !h || w > UINT32_MAX / 4 / h)
        return SDL_SetError("invalid GPU target dimensions");
    if (target->samples != 1 && target->samples != 4)
        return SDL_SetError("GPU target samples must be 1 or 4");
    if (target->post > 1 || (target->post && !surface))
        return SDL_SetError("GPU target post must be 0, or 1 for a surface session");
    SDL_GPUSampleCount samples = target->samples == 4 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_1;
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
    gpu.surface = surface;
    gpu.capacity = (Uint32)capacity;
    SDL_GPUTextureFormat output = target->post ? SCENE : COLOR;
    if (samples == SDL_GPU_SAMPLECOUNT_4 &&
        (!SDL_GPUTextureSupportsSampleCount(gpu.device, output, samples) ||
         !SDL_GPUTextureSupportsSampleCount(gpu.device, DEPTH, samples))) {
        SDL_SetError("GPU does not support 4x MSAA for color and depth");
        goto fail;
    }
    if (window) {
        gpu.window = SDL_CreateWindow("Blood Engine", w, h, 0);
        if (!gpu.window || !SDL_ClaimWindowForGPUDevice(gpu.device, gpu.window)) goto fail;
        gpu.claimed = true;
    } else if (!ensure_download()) goto fail;
    SDL_GPUTextureCreateInfo texture = {
        .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1,
        .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    };
    gpu.color = SDL_CreateGPUTexture(gpu.device, &texture);
    if (!gpu.color) goto fail;
    // Presentation and readback always consume the single-sample color texture.
    texture.format = output;
    if (target->post) {
        SDL_GPUSampler *nearest = SDL_CreateGPUSampler(gpu.device, &(SDL_GPUSamplerCreateInfo){
            .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST,
            .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        });
        if (!nearest) goto fail;
        gpu.scene[0].sampler = gpu.scene[1].sampler = nearest;
        for (int i = 0; i < 2; ++i)
            if (!(gpu.scene[i].texture = SDL_CreateGPUTexture(gpu.device, &texture))) goto fail;
        if (!post_pipeline()) goto fail;
    }
    texture.sample_count = samples;
    if (samples == SDL_GPU_SAMPLECOUNT_4) {
        texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        for (Uint32 i = 0; i <= target->post; ++i)
            if (!(gpu.msaa[i] = SDL_CreateGPUTexture(gpu.device, &texture))) goto fail;
    }
    texture.format = DEPTH;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    gpu.depth = SDL_CreateGPUTexture(gpu.device, &texture);
    if (!gpu.depth || !pipelines(stride, samples, cull)) goto fail;
    Uint32 bytes = (Uint32)capacity * stride;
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

bool gpu_reserve(Uint64 capacity, const Target *target, bool window) {
    return reserve(capacity, target, window, false, SDL_GPU_CULLMODE_BACK);
}

static bool array_info(const ImageSize *size, size_t bytes, SDL_GPUTextureCreateInfo *info) {
    if (!size || !size->width || !size->height || size->width > UINT32_MAX / 4 / size->height ||
        bytes > UINT32_MAX) return false;
    Uint32 layer_bytes = size->width * size->height * 4;
    Uint32 layers = (Uint32)bytes / layer_bytes;
    if (bytes % layer_bytes || layers < 2 || layers > 64) return false;
    Uint32 levels = 1;
    for (Uint32 n = SDL_max(size->width, size->height); n > 1; n >>= 1) ++levels;
    *info = (SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D_ARRAY, .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = size->width, .height = size->height, .layer_count_or_depth = layers, .num_levels = levels,
    };
    return true;
}

static bool surface(Uint64 capacity, const Target *target, bool window, SDL_GPUCullMode cull,
                    const ImageSize *first_size, const Uint8 *first, size_t first_len,
                    const ImageSize *second_size, const Uint8 *second, size_t second_len) {
    SDL_GPUTextureCreateInfo arrays[2];
    if (!first || !array_info(first_size, first_len, &arrays[0]))
        return SDL_SetError("invalid first surface array dimensions or RGBA layer count");
    if (!second || !array_info(second_size, second_len, &arrays[1]))
        return SDL_SetError("invalid second surface array dimensions or RGBA layer count");
    if (!reserve(capacity, target, window, true, cull)) return false;

    Uint32 levels = SDL_max(arrays[0].num_levels, arrays[1].num_levels);
    SDL_GPUSampler *sampler = SDL_CreateGPUSampler(gpu.device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR, .max_lod = (float)(levels - 1),
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
    });
    SDL_GPUTransferBuffer *staging = NULL;
    if (!sampler) goto fail;
    gpu.images[0].sampler = gpu.images[1].sampler = sampler;
    staging = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)SDL_max(first_len, second_len),
    });
    if (!staging) goto fail;
    for (int i = 0; i < 2; ++i) {
        const SDL_GPUTextureCreateInfo *info = &arrays[i];
        SDL_GPUTexture *texture = SDL_CreateGPUTexture(gpu.device, info);
        if (!texture) goto fail;
        gpu.images[i].texture = texture;
        void *pixels = SDL_MapGPUTransferBuffer(gpu.device, staging, true);
        if (!pixels) goto fail;
        Uint32 layer_bytes = info->width * info->height * 4;
        SDL_memcpy(pixels, i ? second : first, layer_bytes * info->layer_count_or_depth);
        SDL_UnmapGPUTransferBuffer(gpu.device, staging);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        if (!cmd) goto fail;
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        // Array layers are separate slices, each with depth one. Keep prior layers intact.
        for (Uint32 layer = 0; layer < info->layer_count_or_depth; ++layer)
            SDL_UploadToGPUTexture(copy,
                &(SDL_GPUTextureTransferInfo){ .transfer_buffer = staging, .offset = layer * layer_bytes },
                &(SDL_GPUTextureRegion){ .texture = texture, .layer = layer, .w = info->width, .h = info->height, .d = 1 },
                false);
        SDL_EndGPUCopyPass(copy);
        if (info->num_levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, texture);
        if (!SDL_SubmitGPUCommandBuffer(cmd)) goto fail;
    }
    SDL_ReleaseGPUTransferBuffer(gpu.device, staging);
    return true;
fail:
    error("surface");
    if (staging) SDL_ReleaseGPUTransferBuffer(gpu.device, staging);
    gpu_close();
    return false;
}

bool gpu_surface(Uint64 capacity, const Target *target, bool window,
                 const ImageSize *first_size, const Uint8 *first, size_t first_len,
                 const ImageSize *second_size, const Uint8 *second, size_t second_len) {
    return surface(capacity, target, window, SDL_GPU_CULLMODE_BACK,
                   first_size, first, first_len, second_size, second, second_len);
}

bool gpu_surface_no_cull(Uint64 capacity, const Target *target, bool window,
                         const ImageSize *first_size, const Uint8 *first, size_t first_len,
                         const ImageSize *second_size, const Uint8 *second, size_t second_len) {
    return surface(capacity, target, window, SDL_GPU_CULLMODE_NONE,
                   first_size, first, first_len, second_size, second, second_len);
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
    { SDL_SCANCODE_Q, 65536 }, { SDL_SCANCODE_G, 524288 },
};

enum { MOUSE_PRIMARY = 131072, MOUSE_SECONDARY = 262144 };

Uint32 gpu_keys(void) { return gpu.keys; }
Uint32 gpu_pressed(void) { return gpu.pressed; }
float gpu_mouse_dx(void) { return gpu.dx; }
float gpu_mouse_dy(void) { return gpu.dy; }

bool gpu_relative(bool enabled) {
    if (!gpu.window) return false;
    if (SDL_GetWindowRelativeMouseMode(gpu.window) == enabled) return true;
    if (!SDL_SetWindowRelativeMouseMode(gpu.window, enabled)) return false;
    gpu.dx = gpu.dy = 0;
    return true;
}

Uint8 gpu_poll(void) {
    if (!gpu.window) return 0;
    bool relative = SDL_GetWindowRelativeMouseMode(gpu.window);
    gpu.dx = gpu.dy = 0;
    gpu.pressed = 0;
    SDL_Event e;
    bool close = false, toggle = false;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) close = true;
        if (SDL_GetWindowFromEvent(&e) != gpu.window) continue;
        if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) close = true;
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
            // Discard the whole poll across a focus boundary, including any cursor warp.
            relative = false;
            gpu.dx = gpu.dy = 0;
        }
        if (relative && e.type == SDL_EVENT_MOUSE_MOTION) {
            gpu.dx += e.motion.xrel;
            gpu.dy += e.motion.yrel;
        }
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            if (e.button.button == SDL_BUTTON_LEFT) gpu.pressed |= MOUSE_PRIMARY;
            if (e.button.button == SDL_BUTTON_RIGHT) gpu.pressed |= MOUSE_SECONDARY;
        }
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
    if (SDL_GetKeyboardFocus() != gpu.window) {
        gpu.dx = gpu.dy = 0;
    } else {
        SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);
        if (buttons & SDL_BUTTON_LMASK) gpu.keys |= MOUSE_PRIMARY;
        if (buttons & SDL_BUTTON_RMASK) gpu.keys |= MOUSE_SECONDARY;
    }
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
    bool capture = len != 0;
    if (!gpu.count || (capture ? !rgb || len != t.width * t.height * 3 : !gpu.window))
        return SDL_SetError("invalid GPU session or RGB buffer size");
    if (capture && !ensure_download()) return error("download buffer");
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
        // A minimized window can still render a fresh frame for capture.
        if (!swap && !capture) {
            SDL_Delay(16);
            return SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    // The second output exists only with post and clears to zero.
    SDL_GPUColorTargetInfo outputs[2] = { { .clear_color = { t.r, t.g, t.b, 1 } } };
    for (Uint32 i = 0; i <= t.post; ++i) {
        SDL_GPUTexture *single = t.post ? gpu.scene[i].texture : gpu.color;
        outputs[i].texture = gpu.msaa[i] ? gpu.msaa[i] : single;
        outputs[i].resolve_texture = gpu.msaa[i] ? single : NULL;
        outputs[i].load_op = SDL_GPU_LOADOP_CLEAR;
        outputs[i].store_op = gpu.msaa[i] ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo z = {
        .texture = gpu.depth, .clear_depth = 1,
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, outputs, t.post + 1, &z);
    SDL_GPUGraphicsPipeline *bound = gpu.pipeline[depth];
    SDL_BindGPUGraphicsPipeline(pass, bound);
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = gpu.vertices }, 1);
    if (gpu.surface) {
        SDL_BindGPUFragmentSamplers(pass, 0, gpu.images, 2);
        SDL_PushGPUVertexUniformData(cmd, 0, gpu.params, sizeof(gpu.params));
        SDL_PushGPUFragmentUniformData(cmd, 0, gpu.params, sizeof(gpu.params));
    }
    if (gpu.use_spans) {
        SDL_GPUGraphicsPipeline *culled = gpu.culled[depth] ? gpu.culled[depth] : bound;
        for (size_t i = 0; i < gpu.span_count; ++i) {
            Span s = gpu.spans[i];
            SDL_GPUGraphicsPipeline *next = s.cull_back ? culled : gpu.pipeline[depth];
            if (next != bound) {
                SDL_BindGPUGraphicsPipeline(pass, next);
                bound = next;
            }
            SDL_DrawGPUPrimitives(pass, s.count, 1, s.first, 0);
        }
    } else {
        SDL_DrawGPUPrimitives(pass, gpu.count, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
    if (gpu.post) {
        // Clear so that a discarded or uncovered pixel stays repeatable.
        pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
            .texture = gpu.color, .clear_color = { 0, 0, 0, 1 },
            .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
        }, 1, NULL);
        SDL_BindGPUGraphicsPipeline(pass, gpu.post);
        SDL_BindGPUFragmentSamplers(pass, 0, gpu.scene, 2);
        SDL_PushGPUFragmentUniformData(cmd, 0, gpu.params, sizeof(gpu.params));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    if (swap) {
        SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
            .source = { .texture = gpu.color, .w = t.width, .h = t.height },
            .destination = { .texture = swap, .w = w, .h = h },
            .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR,
        });
    }
    if (capture) return readback(cmd, rgb);
    return SDL_SubmitGPUCommandBuffer(cmd) || error("present");
}
