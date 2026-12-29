#include "facts.h"
#include "instances.h"
#include "code.h"
#include "controls.h"
#include "corners.h"
#include "half.h"
#include "passes.h"
#include "targets.h"
#include "uploads.h"
#include <stddef.h>
#include <stdio.h>

typedef struct { float x, y, z, r, g, b; } Vertex;
typedef struct { float x, y, u, v, r, g, b, a; Uint32 sheet; } OverlayVertex;
typedef struct { Uint32 x, y, width, height; } Rect;
typedef struct { Uint32 first, count, cull_back, premultiplied, shader; } Span;
typedef struct { Uint32 first, count, faces; } Caster;
typedef struct { void *items; size_t count, capacity; } RangeList;
typedef struct { Uint32 shader, input, cull_back, premultiplied; } Way;
enum { SHADOW_COLUMNS = 3, SHADOW_ROWS = 2 };
enum { MIN_UNIFORM_VEC4S = 8, MAX_UNIFORM_VEC4S = 32 };
enum { MAX_TIMED_FRAMES = 1000 };
enum { MAX_BUILDERS = 8 };
// Vertex inputs: the uploaded triangle list, then indexed instances without and with joints.
enum { LIST, INSTANCED, SKINNED, INPUTS };
// The passes over the finished scene: post, and polish over what post wrote.
enum { POST, POLISH, ENDS };
// Way.input of a post or polish shader, which draw no vertices of the scene.
enum { POST_INPUT = INPUTS, POSTS = 8, SHADERS = FRAGMENTS + ENDS * POSTS };
enum { POLISH_FLOATS = 32 };
enum { HIDDEN_FRAMES = 3 };
// Depth states of a main pipeline: no test, test and write, or shade what the pre-pass left visible.
enum { DEPTH_OFF, DEPTH_LESS, DEPTH_EQUAL, DEPTH_MODES };

typedef struct {
    SDL_GPUBuffer *vertices;
    SDL_GPUTransferBuffer *upload;
    Uint32 capacity, count;
} VertexBuffer;

typedef struct {
    SDL_GPUTextureSamplerBinding atlas;
    SDL_GPUGraphicsPipeline *pipeline, *window_pipeline; // Into color, and straight into the window.
    VertexBuffer mesh;
    bool waiting; // mesh.upload holds vertices for the next frame's copy pass.
    ImageSize size;
    Uint32 sheets, filled; // How many there are, and a mask of those that hold an image.
    bool stays;            // Opened by overlay_sheets, so unload keeps everything but the vertices.
} Overlay;

enum { MAX_SHEETS = 16 };

// What the passes after the scene draw with, so that the last frame can be finished again.
typedef struct {
    Uint32 shader[ENDS];
    float params[MAX_UNIFORM_VEC4S * 4]; // Only the first target.uniform_vec4s float4 values are in use.
    float own[POLISH_FLOATS];            // Of the polish shader alone.
    Uint32 overlay;
} Ending;

// One session on the main thread. No borrowed Blood storage survives a call.
// release_scene lists the fields that outlive a scene. Everything else belongs to it.
static struct Session {
    SDL_GPUDevice *device;
    SDL_Window *window;
    bool claimed;
    bool kept;   // unload handed over this device and window. Only close releases them.
    bool loaded; // The scene below is open.
    bool drawn;  // color holds a frame of this scene, unless the last one went straight to the window.
    // The loading picture: from unload or surface_layers until the scene draws its first frame.
    SDL_GPUTexture *picture;
    SDL_GPUTransferBuffer *picture_download;
    ImageSize picture_size;
    Target target;
    SDL_GPUTexture *color, *msaa[2], *depth;
    VertexBuffer mesh;
    Corners corners; // Which vertex of mesh stands at each corner, after upload_shared.
    Overlay overlay;
    Uint32 keys, pressed;
    float dx, dy;
    float wheel; // Unspent fraction of a wheel step, positive away from the user.
    Instances instances;
    SDL_GPUShader *vs[INPUTS], *fs[FRAGMENTS]; // Numbered fragment shaders load on first use.
    bool whole[FRAGMENTS];     // Known once the shader is loaded. Others stay out of the pre-pass.
    SDL_GPUShader *depth_only; // The empty fragment shader.
    SDL_GPUGraphicsPipeline *prepass[INPUTS][2]; // By effective back-face culling.
    Uint32 samplers; // Of every fragment shader in this session.
    // One more than the fragment shader that draws for spans and meshes that ask for this one, or 0 for itself.
    Uint32 stand_in[FRAGMENTS];
    // Indexed by vertex input, fragment shader, blending, effective back-face culling and depth state.
    SDL_GPUGraphicsPipeline *pipeline[INPUTS][FRAGMENTS][BLENDS][2][DEPTH_MODES];
    bool cull_back;
    SDL_GPUTransferBuffer *download, *patch;
    Uint32 patch_bytes;
    Uploads patches; // With fewer_copies, instead of patch.
    bool surface, use_spans;
    RangeList spans, casters;
    // The surface arrays in the caller's order. All share one sampler.
    SDL_GPUTextureSamplerBinding images[MAX_ARRAYS];
    Layers layers; // Unused after surface and surface_no_cull, which fill every layer themselves.
    Textures textures;
    Tables tables;
    Passes passes;
    bool depth_read; // Passes can sample scene_depth.
    SceneDistance distance; // Replaces depth there when depth has several samples.
    HalfLayer half;
    SDL_GPUFence *hidden[HIDDEN_FRAMES]; // Of frames that frame_hidden submitted.
    Uint32 next_hidden;
    SDL_GPUSampler *nearest;
    // Resolved scene and auxiliary outputs, then the optional prefilter pyramid.
    SDL_GPUTextureSamplerBinding scene[3];
    ImageSize prefilter_size;
    SDL_GPUGraphicsPipeline *prefilter;
    // By pass and shader, into color and into the window's image format.
    SDL_GPUGraphicsPipeline *post[ENDS][POSTS][2];
    // With target.polish, what post wrote. Polish reads it with linear filtering.
    SDL_GPUTextureSamplerBinding posted;
    // Upscaled to the target size, then sharpened. Post reads the second one instead of scene[0].
    SDL_GPUTexture *upscaled[2];
    SDL_GPUGraphicsPipeline *upscale[2];
    SDL_GPUShader *post_vs, *post_fs[ENDS][POSTS]; // Numbered ones load on first use.
    // Six point light faces, drawn before the surface pass that samples them. With SHADOW_D16
    // the atlas is its own depth buffer and shadow_depth stays empty.
    SDL_GPUTexture *shadow, *shadow_depth;
    SDL_GPUGraphicsPipeline *shadow_pipeline[INPUTS];
    SDL_GPUSampler *compare;                  // Hardware depth comparison, with SHADOW_D16.
    SDL_GPUGraphicsPipeline *clear_face;      // Resets one cell of an atlas that keeps others.
    Uint32 keep_faces, drawn_faces;           // Masks: requested to stay, and holding a drawn face.
    // Its params go to every shader. overlay counts the vertices when a frame begins.
    Ending ending;
    // What the last frame needs to be finished again, into color, when it went straight to the window.
    bool only_in_window;
    bool keep_pace; // Never wait for the desktop to show a frame.
    Ending shown;
} gpu;

static void release_vertices(VertexBuffer *buffer) {
    if (buffer->upload) SDL_ReleaseGPUTransferBuffer(gpu.device, buffer->upload);
    if (buffer->vertices) SDL_ReleaseGPUBuffer(gpu.device, buffer->vertices);
}

static void release_overlay(Overlay *overlay) {
    release_vertices(&overlay->mesh);
    if (overlay->atlas.texture) SDL_ReleaseGPUTexture(gpu.device, overlay->atlas.texture);
    if (overlay->atlas.sampler) SDL_ReleaseGPUSampler(gpu.device, overlay->atlas.sampler);
    if (overlay->pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu.device, overlay->pipeline);
    if (overlay->window_pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu.device, overlay->window_pipeline);
}

static void release_picture(void) {
    if (gpu.picture) SDL_ReleaseGPUTexture(gpu.device, gpu.picture);
    if (gpu.picture_download) SDL_ReleaseGPUTransferBuffer(gpu.device, gpu.picture_download);
    gpu.picture = NULL;
    gpu.picture_download = NULL;
}

// Threads that compile fragment shaders, one way of one shader each at a time. Whatever belongs to a
// shader with ways left is theirs. The frame loop reads the rest meanwhile.
static struct {
    SDL_Thread *threads[MAX_BUILDERS];
    int count;
    SDL_Mutex *queue;               // Guards taken.
    SDL_Mutex *opening[SHADERS];    // Only one thread loads a shader, and the others with its ways wait.
    SDL_AtomicInt left[SHADERS];    // Ways of each shader that are not over, built or failed.
    SDL_AtomicInt done, stop;       // Ways that are over, and whether to begin another.
    Way *ways;
    bool *taken;
    size_t way_count;
    SDL_GPUTextureFormat window;    // What post draws into when a frame goes straight to it, or 0.
} builders;

// The place of its shader in opening and left. Post and polish shaders come after the others.
static Uint32 end_place(int end, Uint32 number) { return FRAGMENTS + (Uint32)end * POSTS + number; }
static Uint32 shader_of(Way way) {
    return way.input >= POST_INPUT ? end_place((int)(way.input - POST_INPUT), way.shader) : way.shader;
}

// Wait until no thread builds. Call it before releasing any shader or pipeline.
static void builders_join(void) {
    for (int i = 0; i < builders.count; ++i) SDL_WaitThread(builders.threads[i], NULL);
    builders.count = 0;
    builders.way_count = 0;
    SDL_free(builders.ways);
    SDL_free(builders.taken);
    builders.ways = NULL;
    builders.taken = NULL;
    for (int i = 0; i < SHADERS; ++i) {
        SDL_DestroyMutex(builders.opening[i]);
        builders.opening[i] = NULL;
        SDL_SetAtomicInt(&builders.left[i], 0);
    }
    SDL_DestroyMutex(builders.queue);
    builders.queue = NULL;
}

// The same for a scene that goes away. It waits only for what a driver has in its hands.
static void builders_drop(void) {
    SDL_SetAtomicInt(&builders.stop, 1);
    builders_join();
    SDL_SetAtomicInt(&builders.stop, 0);
}

// Release every fragment shader and pipeline whose inputs Gpu.textures or Gpu.tables changes.
// The next frame loads them again.
static void release_fragments(void) {
    builders_drop();
    SDL_GPUGraphicsPipeline **pipelines = &gpu.pipeline[0][0][0][0][0];
    for (size_t i = 0; i < sizeof(gpu.pipeline) / sizeof(*pipelines); ++i) {
        if (pipelines[i]) SDL_ReleaseGPUGraphicsPipeline(gpu.device, pipelines[i]);
        pipelines[i] = NULL;
    }
    for (int i = 0; i < FRAGMENTS; ++i) {
        if (gpu.fs[i]) SDL_ReleaseGPUShader(gpu.device, gpu.fs[i]);
        gpu.fs[i] = NULL;
    }
    for (int i = 0; i < ENDS * POSTS; ++i) {
        int end = i / POSTS, number = i % POSTS;
        for (int k = 0; k < 2; ++k) {
            SDL_GPUGraphicsPipeline **slot = &gpu.post[end][number][k];
            if (*slot) SDL_ReleaseGPUGraphicsPipeline(gpu.device, *slot);
            *slot = NULL;
        }
        if (gpu.post_fs[end][number]) SDL_ReleaseGPUShader(gpu.device, gpu.post_fs[end][number]);
        gpu.post_fs[end][number] = NULL;
    }
}

// Wait for a hidden frame, if any. SDL reuses a released fence at once, so release it afterwards.
static bool settle(SDL_GPUFence **fence) {
    bool done = !*fence || SDL_WaitForGPUFences(gpu.device, true, fence, 1);
    if (*fence) SDL_ReleaseGPUFence(gpu.device, *fence);
    *fence = NULL;
    return done;
}

// Release the scene. Keep the device, the window, input state, the loading picture and overlay sheets.
static void release_scene(void) {
    builders_drop();
    SDL_GPUDevice *dev = gpu.device;
    for (int i = 0; i < HIDDEN_FRAMES; ++i) settle(&gpu.hidden[i]);
    Overlay overlay = { 0 };
    if (gpu.overlay.stays) {
        overlay = gpu.overlay;
        overlay.waiting = false;
        overlay.mesh.count = 0;
    } else {
        release_overlay(&gpu.overlay);
    }
    release_vertices(&gpu.mesh);
    corners_close(&gpu.corners, dev);
    instances_close(&gpu.instances, dev);
    layers_close(&gpu.layers, dev);
    textures_close(&gpu.textures, dev);
    tables_close(&gpu.tables, dev);
    passes_close(&gpu.passes, dev);
    half_close(&gpu.half, dev);
    distance_close(&gpu.distance, dev);
    if (gpu.download) SDL_ReleaseGPUTransferBuffer(dev, gpu.download);
    if (gpu.patch) SDL_ReleaseGPUTransferBuffer(dev, gpu.patch);
    uploads_close(&gpu.patches, dev);
    SDL_free(gpu.spans.items);
    SDL_free(gpu.casters.items);
    if (gpu.color) SDL_ReleaseGPUTexture(dev, gpu.color);
    if (gpu.depth) SDL_ReleaseGPUTexture(dev, gpu.depth);
    if (gpu.shadow) SDL_ReleaseGPUTexture(dev, gpu.shadow);
    if (gpu.shadow_depth) SDL_ReleaseGPUTexture(dev, gpu.shadow_depth);
    // The image bindings share one sampler. The scene and shadow bindings share nearest.
    if (gpu.images[0].sampler) SDL_ReleaseGPUSampler(dev, gpu.images[0].sampler);
    if (gpu.nearest) SDL_ReleaseGPUSampler(dev, gpu.nearest);
    if (gpu.compare) SDL_ReleaseGPUSampler(dev, gpu.compare);
    if (gpu.clear_face) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.clear_face);
    if (gpu.scene[2].sampler) SDL_ReleaseGPUSampler(dev, gpu.scene[2].sampler);
    if (gpu.scene[2].texture) SDL_ReleaseGPUTexture(dev, gpu.scene[2].texture);
    if (gpu.prefilter) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.prefilter);
    if (gpu.post_vs) SDL_ReleaseGPUShader(dev, gpu.post_vs);
    if (gpu.posted.texture) SDL_ReleaseGPUTexture(dev, gpu.posted.texture);
    if (gpu.posted.sampler) SDL_ReleaseGPUSampler(dev, gpu.posted.sampler);
    for (int i = 0; i < MAX_ARRAYS; ++i)
        if (gpu.images[i].texture) SDL_ReleaseGPUTexture(dev, gpu.images[i].texture);
    for (int i = 0; i < 2; ++i) {
        if (gpu.scene[i].texture) SDL_ReleaseGPUTexture(dev, gpu.scene[i].texture);
        if (gpu.msaa[i]) SDL_ReleaseGPUTexture(dev, gpu.msaa[i]);
        if (gpu.upscaled[i]) SDL_ReleaseGPUTexture(dev, gpu.upscaled[i]);
        if (gpu.upscale[i]) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.upscale[i]);
    }
    for (int input = 0; input < INPUTS; ++input) {
        for (int i = 0; i < 2; ++i)
            if (gpu.prepass[input][i]) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.prepass[input][i]);
        if (gpu.shadow_pipeline[input]) SDL_ReleaseGPUGraphicsPipeline(dev, gpu.shadow_pipeline[input]);
        if (gpu.vs[input]) SDL_ReleaseGPUShader(dev, gpu.vs[input]);
    }
    release_fragments();
    if (gpu.depth_only) SDL_ReleaseGPUShader(dev, gpu.depth_only);
    gpu = (struct Session){
        .device = dev, .window = gpu.window, .claimed = gpu.claimed, .kept = gpu.kept,
        .picture = gpu.picture, .picture_download = gpu.picture_download, .picture_size = gpu.picture_size,
        .keys = gpu.keys, .pressed = gpu.pressed, .dx = gpu.dx, .dy = gpu.dy, .wheel = gpu.wheel,
        .overlay = overlay,
    };
}

void gpu_close(void) {
    if (!gpu.device) return;
    if (gpu.window && SDL_GetWindowRelativeMouseMode(gpu.window))
        SDL_SetWindowRelativeMouseMode(gpu.window, false);
    if (gpu.claimed) SDL_ReleaseWindowFromGPUDevice(gpu.device, gpu.window);
    if (gpu.window) SDL_DestroyWindow(gpu.window);
    release_scene();
    release_overlay(&gpu.overlay);
    release_picture();
    controls_close();
    SDL_DestroyGPUDevice(gpu.device);
    SDL_zero(gpu);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

static void discard(void);
static ShaderFacts facts; // Of the last loaded shader.

// Load NAME.vert or NAME.frag from beside the executable. Solid Metal shaders share one file.
static SDL_GPUShader *shader(const char *name, SDL_GPUShaderStage stage, Uint32 uniforms, Uint32 samplers,
                             Uint32 storage) {
    bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    const char *kind = vertex ? ".vert" : ".frag", *entry = "main0";
    if (!gpu.surface) {
        if (uses_metal(gpu.device)) kind = "";
        entry = vertex ? "solid_vertex" : "solid_fragment";
    }
    return load_shader(gpu.device, name, kind, entry, stage, uniforms, samplers, storage, &facts);
}

#define SHADOW SDL_GPU_TEXTUREFORMAT_R32_FLOAT
#define SURFACE_DEPTH SDL_GPU_TEXTUREFORMAT_D32_FLOAT

static SDL_GPUTextureFormat depth_format(void) {
    return gpu.surface ? SURFACE_DEPTH : SDL_GPU_TEXTUREFORMAT_D16_UNORM;
}

static Uint32 vertex_size(bool surface) {
    return surface ? SURFACE_FLOATS * sizeof(float) : sizeof(Vertex);
}

typedef struct {
    SDL_GPUVertexBufferDescription buffers[3];
    SDL_GPUVertexAttribute attributes[7];
} VertexLayout;

// Describe one vertex input. Instances read the surface attributes from slot 0, one instance
// index per instance from slot 1 and, when skinned, four joints and weights from slot 2.
static SDL_GPUVertexInputState vertex_input(VertexLayout *layout, int input) {
    SDL_GPUVertexAttribute *attributes = layout->attributes;
    Uint32 count = gpu.surface ? 4 : 2;
    Uint32 step = gpu.surface ? 4 * sizeof(float) : offsetof(Vertex, r);
    for (Uint32 i = 0; i < count; ++i)
        attributes[i] = (SDL_GPUVertexAttribute){
            .location = i, .offset = i * step,
            .format = gpu.surface ? SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4 : SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
        };
    layout->buffers[0] = (SDL_GPUVertexBufferDescription){ .pitch = vertex_size(gpu.surface) };
    layout->buffers[1] = (SDL_GPUVertexBufferDescription){
        .slot = 1, .pitch = sizeof(Uint32), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE,
    };
    layout->buffers[2] = (SDL_GPUVertexBufferDescription){ .slot = 2, .pitch = sizeof(Skin) };
    if (input != LIST)
        attributes[count++] = (SDL_GPUVertexAttribute){
            .location = 4, .buffer_slot = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_UINT,
        };
    if (input == SKINNED) {
        attributes[count++] = (SDL_GPUVertexAttribute){
            .location = 5, .buffer_slot = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4,
        };
        attributes[count++] = (SDL_GPUVertexAttribute){
            .location = 6, .buffer_slot = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM,
            .offset = offsetof(Skin, weights),
        };
    }
    return (SDL_GPUVertexInputState){
        .vertex_buffer_descriptions = layout->buffers, .num_vertex_buffers = (Uint32)input + 1,
        .vertex_attributes = attributes, .num_vertex_attributes = count,
    };
}

// Load surface.frag at open and each numbered fragment shader before its first pipeline.
static bool open_fragment(Uint32 fragment) {
    if (gpu.fs[fragment]) return true;
    if (!gpu.surface) {
        gpu.fs[fragment] = shader("solid", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, gpu.samplers, gpu.tables.count);
        gpu.whole[fragment] = facts.whole;
        return gpu.fs[fragment] != NULL;
    }
    // Builders run this side by side, so it keeps its own facts.
    char name[16];
    ShaderFacts own;
    SDL_snprintf(name, sizeof(name), fragment ? "surface_%u" : "surface", fragment);
    gpu.fs[fragment] = load_shader(gpu.device, name, ".frag", "main0", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, gpu.samplers,
                                   gpu.tables.count, &own);
    gpu.whole[fragment] = gpu.fs[fragment] && own.whole;
    return gpu.fs[fragment] != NULL;
}

// Load the vertex shader of one input. The pre-pass and the main pass must compute equal depths.
static bool open_vertex(int input) {
    static const char *const names[INPUTS] = { "surface", "instanced", "skinned" };
    if (gpu.vs[input]) return true;
    const char *name = gpu.surface ? names[input] : "solid";
    SDL_GPUShader *vs = shader(name, SDL_GPU_SHADERSTAGE_VERTEX, gpu.surface, 0, (Uint32)input);
    if (vs && gpu.target.prepass && !facts.invariant) {
        SDL_ReleaseGPUShader(gpu.device, vs);
        return SDL_SetError("prepass needs `invariant gl_Position;` in %s.vert", name);
    }
    gpu.vs[input] = vs;
    return vs != NULL;
}

static bool open_depth_only(void) {
    if (!gpu.depth_only) gpu.depth_only = shader("depth", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 0);
    return gpu.depth_only != NULL;
}

// Draw depth alone into the targets of the main pass.
static SDL_GPUGraphicsPipeline *prepass_pipeline(int input, bool cull_back) {
    VertexLayout layout;
    SDL_GPUColorTargetDescription outputs[2] = {
        { .format = output_format(&gpu.target, 0), .blend_state.enable_color_write_mask = true },
        { .format = output_format(&gpu.target, 1), .blend_state.enable_color_write_mask = true },
    };
    return SDL_CreateGPUGraphicsPipeline(gpu.device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = gpu.vs[input], .fragment_shader = gpu.depth_only,
        .vertex_input_state = vertex_input(&layout, input),
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .multisample_state = { .sample_count = sample_count(&gpu.target) },
        .depth_stencil_state = {
            .enable_depth_test = true, .enable_depth_write = true, .compare_op = SDL_GPU_COMPAREOP_LESS,
        },
        .rasterizer_state = {
            .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
            .cull_mode = cull_back ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE,
            .enable_depth_clip = true,
        },
        .target_info = {
            .color_target_descriptions = outputs, .num_color_targets = gpu.target.post ? 2 : 1,
            .depth_stencil_format = depth_format(), .has_depth_stencil_target = true,
        },
    });
}

static SDL_GPUGraphicsPipeline *main_pipeline(int input, Uint32 fragment, Uint32 blend, bool cull_back, int mode) {
    VertexLayout layout;
    SDL_GPUColorTargetDescription outputs[2] = {
        { .format = output_format(&gpu.target, 0) }, { .format = output_format(&gpu.target, 1) },
    };
    if (blend) {
        outputs[0].blend_state = (SDL_GPUColorTargetBlendState){
            .enable_blend = true,
            .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            .enable_color_write_mask = true,
            .color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B,
        };
        outputs[1].blend_state.enable_color_write_mask = true; // Zero mask preserves all channels.
    }
    if (blend == BLEND_HALF) {
        // The layer starts clear and collects opacity, which later covers the scene.
        outputs[0].format = HALF_COLOR;
        outputs[0].blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        outputs[0].blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        outputs[0].blend_state.color_write_mask |= SDL_GPU_COLORCOMPONENT_A;
    }
    SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader = gpu.vs[input], .fragment_shader = gpu.fs[fragment],
        .vertex_input_state = vertex_input(&layout, input),
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        // The half-size layer always has one sample.
        .multisample_state = { .sample_count = blend == BLEND_HALF ? SDL_GPU_SAMPLECOUNT_1 : sample_count(&gpu.target) },
        .depth_stencil_state = {
            .enable_depth_test = mode != DEPTH_OFF, .enable_depth_write = mode == DEPTH_LESS && !blend,
            .compare_op = mode == DEPTH_EQUAL ? SDL_GPU_COMPAREOP_EQUAL : SDL_GPU_COMPAREOP_LESS,
        },
        .rasterizer_state = {
            .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
            .cull_mode = cull_back ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE,
            .enable_depth_clip = true,
        },
        .target_info = {
            .color_target_descriptions = outputs, .num_color_targets = gpu.target.post && blend != BLEND_HALF ? 2 : 1,
            .depth_stencil_format = depth_format(), .has_depth_stencil_target = true,
        },
    };
    return SDL_CreateGPUGraphicsPipeline(gpu.device, &info);
}

static bool open_shaders(SDL_GPUCullMode cull, Uint32 arrays) {
    // A third array always sits behind the shadow slot, so its binding never moves. The comparison
    // sampler takes the last slot of all, so it needs every one before it.
    gpu.samplers = gpu.target.shadow_format == SHADOW_D16 ? FRAGMENT_SLOTS
                 : arrays == 3 ? 4 : arrays && gpu.target.shadow_size ? 3 : arrays;
    gpu.cull_back = cull == SDL_GPU_CULLMODE_BACK;
    if (gpu.target.prepass && !open_depth_only()) return false;
    return open_vertex(LIST) && open_fragment(0);
}

// A fullscreen pass with one output.
static SDL_GPUGraphicsPipeline *post_pipeline(SDL_GPUShader *vs, SDL_GPUShader *fs, SDL_GPUTextureFormat format) {
    return SDL_CreateGPUGraphicsPipeline(gpu.device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = vs, .fragment_shader = fs,
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .enable_depth_clip = true },
        .target_info = {
            .color_target_descriptions = &(SDL_GPUColorTargetDescription){ .format = format },
            .num_color_targets = 1,
        },
    });
}

// The same with a fragment shader that needs no extra inputs.
static SDL_GPUGraphicsPipeline *image_pipeline(SDL_GPUShader *vs, const char *name, SDL_GPUTextureFormat format,
                                               Uint32 samplers) {
    SDL_GPUShader *fs = shader(name, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, samplers, 0);
    if (!fs) return NULL;
    SDL_GPUGraphicsPipeline *pipeline = post_pipeline(vs, fs, format);
    SDL_ReleaseGPUShader(gpu.device, fs);
    return pipeline;
}

// Load post.frag or a numbered one for the current sampler slots, or a polish shader for its two.
static bool post_shader(int end, Uint32 number) {
    SDL_GPUShader **slot = &gpu.post_fs[end][number];
    if (!*slot) {
        const char *base = end == POLISH ? "polish" : "post";
        char name[32];
        if (number) SDL_snprintf(name, sizeof(name), "%s_%u", base, number);
        else SDL_strlcpy(name, base, sizeof(name));
        Uint32 samplers = gpu.samplers == FRAGMENT_SLOTS ? FRAGMENT_SLOTS : 2 + gpu.target.prefilter;
        *slot = end == POLISH ? shader(name, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 2, 0)
                              : shader(name, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, samplers, gpu.tables.count);
    }
    return *slot != NULL;
}

// Build one pipeline of a post or polish shader unless it is there. With polish, post never draws into color or
// the window.
static bool open_post_pipeline(int end, Uint32 number, bool window, SDL_GPUTextureFormat format) {
    if (end == POST && gpu.target.polish) {
        window = false;
        format = POSTED;
    }
    SDL_GPUGraphicsPipeline **slot = &gpu.post[end][number][window];
    if (!*slot && post_shader(end, number)) *slot = post_pipeline(gpu.post_vs, gpu.post_fs[end][number], format);
    return *slot != NULL;
}

static SDL_GPUSampler *trilinear(Uint32 levels, SDL_GPUSamplerAddressMode address, float bias) {
    return SDL_CreateGPUSampler(gpu.device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR, .max_lod = (float)(levels - 1), .mip_lod_bias = bias,
        .address_mode_u = address, .address_mode_v = address,
    });
}

// Make both upscaling passes and their target-size images.
static bool open_upscale(void) {
    static const char *const names[2] = { "easu", "rcas" };
    SDL_GPUShader *vs = shader("cover", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0);
    if (!vs) return false;
    bool done = true;
    for (int i = 0; i < 2 && done; ++i) {
        SDL_GPUTextureFormat format = output_format(&gpu.target, 0);
        gpu.upscaled[i] = SDL_CreateGPUTexture(gpu.device, &(SDL_GPUTextureCreateInfo){
            .width = gpu.target.width, .height = gpu.target.height, .layer_count_or_depth = 1, .num_levels = 1,
            .format = format, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        });
        gpu.upscale[i] = image_pipeline(vs, names[i], format, 1);
        done = gpu.upscaled[i] && gpu.upscale[i];
    }
    SDL_ReleaseGPUShader(gpu.device, vs);
    return done;
}

// Make the image between post and polish, at the target's size, and load the first polish shader.
static bool open_polish(void) {
    gpu.posted.texture = SDL_CreateGPUTexture(gpu.device, &(SDL_GPUTextureCreateInfo){
        .width = gpu.target.width, .height = gpu.target.height, .layer_count_or_depth = 1, .num_levels = 1,
        .format = POSTED, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    });
    gpu.posted.sampler = trilinear(1, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, 0);
    return gpu.posted.texture && gpu.posted.sampler && post_shader(POLISH, 0);
}

static bool open_post(SDL_GPUTextureCreateInfo texture) {
    if (upscales(&gpu.target) && !open_upscale()) return false;
    if (gpu.target.polish && !open_polish()) return false;
    for (int i = 0; i < 2; ++i) {
        gpu.scene[i].sampler = gpu.nearest;
        texture.format = output_format(&gpu.target, (Uint32)i);
        if (!(gpu.scene[i].texture = SDL_CreateGPUTexture(gpu.device, &texture))) return false;
    }
    if (gpu.target.prefilter) {
        texture.format = SCENE;
        texture.width = (texture.width + 1) / 2;
        texture.height = (texture.height + 1) / 2;
        gpu.prefilter_size = (ImageSize){ texture.width, texture.height };
        texture.num_levels = mip_levels(texture.width, texture.height);
        if (!(gpu.scene[2].texture = SDL_CreateGPUTexture(gpu.device, &texture))) return false;
        gpu.scene[2].sampler = trilinear(texture.num_levels, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, 0);
        if (!gpu.scene[2].sampler) return false;
    }
    if (!(gpu.post_vs = shader("post", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0))) return false;
    if (gpu.target.prefilter && !(gpu.prefilter = image_pipeline(gpu.post_vs, "prefilter", SCENE, 2))) return false;
    return post_shader(POST, 0);
}

static SDL_GPUGraphicsPipeline *overlay_pipeline(SDL_GPUTextureFormat format) {
    SDL_GPUShader *vs = shader("overlay", SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, 0);
    if (!vs) return NULL;
    SDL_GPUShader *fs = shader("overlay", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 1, 0);
    SDL_GPUGraphicsPipeline *pipeline = NULL;
    if (fs) {
        SDL_GPUVertexAttribute attributes[] = {
            { .location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4 },
            { .location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(OverlayVertex, r) },
            { .location = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_UINT, .offset = offsetof(OverlayVertex, sheet) },
        };
        SDL_GPUColorTargetDescription output = {
            .format = format,
            .blend_state = {
                .enable_blend = true,
                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
            },
        };
        pipeline = SDL_CreateGPUGraphicsPipeline(gpu.device, &(SDL_GPUGraphicsPipelineCreateInfo){
            .vertex_shader = vs, .fragment_shader = fs,
            .vertex_input_state = {
                .vertex_buffer_descriptions = &(SDL_GPUVertexBufferDescription){ .pitch = sizeof(OverlayVertex) },
                .num_vertex_buffers = 1, .vertex_attributes = attributes, .num_vertex_attributes = SDL_arraysize(attributes),
            },
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            .rasterizer_state = { .cull_mode = SDL_GPU_CULLMODE_NONE, .enable_depth_clip = true },
            .target_info = { .color_target_descriptions = &output, .num_color_targets = 1 },
        });
        SDL_ReleaseGPUShader(gpu.device, fs);
    }
    SDL_ReleaseGPUShader(gpu.device, vs);
    return pipeline;
}

static bool shadow_pipeline(int input) {
    static const char *const names[INPUTS] = { "shadow", "shadow_instanced", "shadow_skinned" };
    // Input numbers equal storage buffer counts: none, instances, then instances and joints.
    SDL_GPUShader *vs = shader(names[input], SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, (Uint32)input);
    if (!vs) return false;
    bool depth_only = gpu.target.shadow_format == SHADOW_D16;
    SDL_GPUShader *fs = depth_only ? gpu.depth_only : shader("shadow", SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 0);
    if (fs) {
        VertexLayout layout;
        gpu.shadow_pipeline[input] = SDL_CreateGPUGraphicsPipeline(gpu.device, &(SDL_GPUGraphicsPipelineCreateInfo){
            .vertex_shader = vs, .fragment_shader = fs,
            .vertex_input_state = vertex_input(&layout, input),
            .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
            // Both sides of a triangle cast shadows.
            .rasterizer_state = { .cull_mode = SDL_GPU_CULLMODE_NONE, .enable_depth_clip = true },
            .depth_stencil_state = {
                .enable_depth_test = true, .enable_depth_write = true, .compare_op = SDL_GPU_COMPAREOP_LESS,
            },
            .target_info = {
                .color_target_descriptions = &(SDL_GPUColorTargetDescription){ .format = SHADOW },
                .num_color_targets = depth_only ? 0 : 1,
                .depth_stencil_format = depth_only ? SDL_GPU_TEXTUREFORMAT_D16_UNORM : SURFACE_DEPTH,
                .has_depth_stencil_target = true,
            },
        });
        if (!depth_only) SDL_ReleaseGPUShader(gpu.device, fs);
    }
    SDL_ReleaseGPUShader(gpu.device, vs);
    return gpu.shadow_pipeline[input] != NULL;
}

static bool open_shadow(void) {
    SDL_GPUTextureCreateInfo texture = {
        .width = gpu.target.shadow_size * SHADOW_COLUMNS, .height = gpu.target.shadow_size * SHADOW_ROWS,
        .layer_count_or_depth = 1, .num_levels = 1,
        .format = SHADOW, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    };
    if (gpu.target.shadow_format == SHADOW_D16) {
        texture.format = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
        texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        gpu.shadow = SDL_CreateGPUTexture(gpu.device, &texture);
        gpu.compare = SDL_CreateGPUSampler(gpu.device, &(SDL_GPUSamplerCreateInfo){
            .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .enable_compare = true, .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
        });
        return gpu.shadow && gpu.compare && open_depth_only() && shadow_pipeline(LIST);
    }
    if (!(gpu.shadow = SDL_CreateGPUTexture(gpu.device, &texture))) return false;
    texture.format = SURFACE_DEPTH;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    if (!(gpu.shadow_depth = SDL_CreateGPUTexture(gpu.device, &texture))) return false;
    return shadow_pipeline(LIST);
}

// Load the far-plane triangle that resets one cell while the others stay.
static bool open_clear_face(void) {
    if (gpu.clear_face) return true;
    SDL_GPUShader *vs = shader("cover", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0);
    if (!vs) return false;
    gpu.clear_face = SDL_CreateGPUGraphicsPipeline(gpu.device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = vs, .fragment_shader = gpu.depth_only,
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .enable_depth_clip = true },
        .depth_stencil_state = {
            .enable_depth_test = true, .enable_depth_write = true, .compare_op = SDL_GPU_COMPAREOP_ALWAYS,
        },
        .target_info = {
            .depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D16_UNORM, .has_depth_stencil_target = true,
        },
    });
    SDL_ReleaseGPUShader(gpu.device, vs);
    return gpu.clear_face != NULL;
}

static bool error(const char *where) {
    fprintf(stderr, "GPU %s: %s\n", where, SDL_GetError());
    return false;
}

static bool reserve_vertices(VertexBuffer *buffer, Uint32 capacity, Uint32 stride) {
    buffer->capacity = capacity;
    Uint32 bytes = capacity * stride;
    buffer->vertices = SDL_CreateGPUBuffer(gpu.device, &(SDL_GPUBufferCreateInfo){
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes,
    });
    if (!buffer->vertices) return false;
    buffer->upload = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
    });
    return buffer->upload != NULL;
}

// Copy bytes into the vertex buffer. Earlier submissions can still read the staging
// buffer, so always cycle it. Cycling the vertex buffer discards its contents.
static bool copy_vertices(VertexBuffer *buffer, SDL_GPUTransferBuffer *staging,
                          const void *data, Uint32 offset, Uint32 bytes, bool cycle) {
    void *p = SDL_MapGPUTransferBuffer(gpu.device, staging, true);
    if (!p) return error("map upload");
    SDL_memcpy(p, data, bytes);
    SDL_UnmapGPUTransferBuffer(gpu.device, staging);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("upload command buffer");
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = staging },
        &(SDL_GPUBufferRegion){ .buffer = buffer->vertices, .offset = offset, .size = bytes }, cycle);
    SDL_EndGPUCopyPass(pass);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        if (cycle) buffer->count = 0;
        return error("upload");
    }
    return true;
}

static bool replace_vertices(VertexBuffer *buffer, const void *vertices, size_t count, Uint32 stride) {
    if ((count && !vertices) || count > buffer->capacity) return SDL_SetError("invalid GPU vertex list");
    // Cycle and draw only the freshly written prefix of the new backing storage.
    if (count && !copy_vertices(buffer, buffer->upload, vertices, 0, (Uint32)count * stride, true)) return false;
    buffer->count = (Uint32)count;
    return true;
}

// Forget everything that chose from the replaced list or changed it.
static void list_replaced(void) {
    uploads_clear(&gpu.patches);
    gpu.use_spans = false;
    gpu.casters.count = 0;
    gpu.keep_faces = 0;
}

static bool upload(const void *vertices, size_t count, bool surface) {
    if (!gpu.loaded || gpu.surface != surface || !count)
        return SDL_SetError("invalid GPU session or vertex list");
    if (count % 3) return SDL_SetError("invalid GPU vertex list");
    if (!replace_vertices(&gpu.mesh, vertices, count, vertex_size(surface))) return false;
    corners_close(&gpu.corners, gpu.device);
    list_replaced();
    return true;
}

bool gpu_update(const Vertex *vertices, size_t count) {
    return upload(vertices, count, false);
}

bool gpu_upload(const float *data, size_t count) {
    if (count % SURFACE_FLOATS) return SDL_SetError("incomplete surface vertex");
    return upload(data, count / SURFACE_FLOATS, true);
}

bool gpu_vertex_room(Uint64 capacity) {
    if (!gpu.loaded || !gpu.surface) return SDL_SetError("vertex room requires a surface session");
    if (gpu.mesh.count) return SDL_SetError("vertex room comes before the first upload");
    Uint32 stride = vertex_size(true);
    if (capacity < 3 || capacity > UINT32_MAX / stride) return SDL_SetError("invalid vertex capacity");
    VertexBuffer next = { 0 };
    if (!reserve_vertices(&next, (Uint32)capacity, stride)) {
        release_vertices(&next);
        return error("vertex buffers");
    }
    release_vertices(&gpu.mesh);
    gpu.mesh = next;
    return true;
}

bool gpu_upload_shared(const float *data, size_t floats, const Uint32 *corners, size_t count) {
    size_t vertices = floats / SURFACE_FLOATS;
    if (!gpu.loaded || !gpu.surface || !vertices || floats % SURFACE_FLOATS || vertices > gpu.mesh.capacity)
        return SDL_SetError("invalid surface session or vertex list");
    Corners next = { 0 };
    if (!corners_open(&next, gpu.device, corners, count, vertices)) return false;
    if (!replace_vertices(&gpu.mesh, data, vertices, vertex_size(true))) {
        corners_close(&next, gpu.device);
        return false;
    }
    corners_close(&gpu.corners, gpu.device);
    gpu.corners = next;
    list_replaced();
    return true;
}

// How many triangle corners the uploaded list has. Spans, casters and patches count in them.
static Uint32 list_length(void) {
    return gpu.corners.buffer ? gpu.corners.count : gpu.mesh.count;
}

// Send the waiting patches now, without a frame.
static bool flush_patches(void) {
    if (!uploads_stage(&gpu.patches, gpu.device)) return error("map patches");
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("patch command buffer");
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    uploads_copy(&gpu.patches, pass, gpu.mesh.vertices);
    SDL_EndGPUCopyPass(pass);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) return error("patches");
    uploads_clear(&gpu.patches);
    return true;
}

bool gpu_patch(Uint32 first, const float *data, size_t count) {
    if (!gpu.surface || !data || !count || count % (3 * SURFACE_FLOATS) || first % 3 ||
        first > list_length() || count / SURFACE_FLOATS > list_length() - first)
        return SDL_SetError("invalid surface session or vertex patch");
    Uint32 vertex = corners_run(&gpu.corners, first, (Uint32)(count / SURFACE_FLOATS));
    if (vertex == UINT32_MAX) return SDL_SetError("the patch from corner %u covers vertices out of order", first);
    Uint32 stride = vertex_size(true);
    Uint32 bytes = (Uint32)(count / SURFACE_FLOATS) * stride;
    if (gpu.target.fewer_copies) {
        // Many patches without a frame must not pile up beyond the size of the list itself.
        if (gpu.patches.bytes > gpu.mesh.capacity * stride - bytes && !flush_patches()) return false;
        return uploads_add(&gpu.patches, vertex * stride, data, bytes);
    }
    if (bytes > gpu.patch_bytes) {
        // Keep this apart from upload, which would cycle storage for the whole capacity.
        Uint32 size = (Uint32)SDL_min((Uint64)gpu.patch_bytes * 2, (Uint64)gpu.mesh.capacity * stride);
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
    return copy_vertices(&gpu.mesh, gpu.patch, data, vertex * stride, bytes, false);
}

static bool valid_range(Uint32 first, Uint32 count, Uint32 end) {
    return first >= end && first % 3 == 0 && count && count % 3 == 0 &&
           first <= list_length() && count <= list_length() - first;
}

static bool copy_ranges(RangeList *list, const void *ranges, size_t count, size_t stride) {
    if (count > list->capacity) {
        // At most one span per triangle.
        size_t capacity = SDL_min(count * 2, list_length() / 3);
        void *items = SDL_realloc(list->items, capacity * stride);
        if (!items) return SDL_OutOfMemory();
        list->items = items;
        list->capacity = capacity;
    }
    if (count) SDL_memcpy(list->items, ranges, count * stride);
    list->count = count;
    return true;
}

bool gpu_spans(const Span *visible, size_t count) {
    if (!gpu.surface || !gpu.mesh.count || (count && !visible) || count > list_length() / 3)
        return SDL_SetError("invalid surface session or span count");
    Uint32 end = 0;
    for (size_t i = 0; i < count; ++i) {
        Span s = visible[i];
        if (s.cull_back > 1 || s.premultiplied >= BLENDS || s.shader >= FRAGMENTS || !valid_range(s.first, s.count, end))
            return SDL_SetError("invalid surface span at index %zu", i);
        if (s.premultiplied == BLEND_HALF && !gpu.half.over)
            return SDL_SetError("span %zu blends at half size, which requires half_layer first", i);
        end = s.first + s.count;
    }
    if (!copy_ranges(&gpu.spans, visible, count, sizeof(*visible))) return false;
    gpu.use_spans = true;
    return true;
}

bool gpu_casters(const Caster *casters, size_t count) {
    if (!gpu.target.shadow_size) return SDL_SetError("casters require a surface session with shadow_size");
    if (!gpu.mesh.count || (count && !casters) || count > list_length() / 3)
        return SDL_SetError("invalid surface session or caster count");
    Uint32 end = 0;
    for (size_t i = 0; i < count; ++i) {
        Caster s = casters[i];
        if (!s.faces || s.faces >= (1u << SHADOW_FACES) || !valid_range(s.first, s.count, end))
            return SDL_SetError("invalid surface caster at index %zu", i);
        end = s.first + s.count;
    }
    return copy_ranges(&gpu.casters, casters, count, sizeof(*casters));
}

bool gpu_keep_faces(Uint32 faces) {
    if (gpu.target.shadow_format != SHADOW_D16)
        return SDL_SetError("keep_faces requires a surface session with shadow_format SHADOW_D16");
    if (faces >= 1u << SHADOW_FACES) return SDL_SetError("keep_faces takes a mask from 0 to 63, not %u", faces);
    if (faces && !open_clear_face()) return false;
    gpu.keep_faces = faces;
    return true;
}

// Load the vertex shaders of one instanced input once per session.
static bool open_input(int input) {
    if (!open_vertex(input)) return false;
    return !gpu.shadow || gpu.shadow_pipeline[input] || shadow_pipeline(input);
}

bool gpu_meshes(const Mesh *meshes, size_t mesh_count, const float *vertices, size_t floats,
                const Uint32 *indices, size_t index_count, const Skin *skins, size_t skin_count,
                Uint32 instances, Uint32 joints) {
    if (!gpu.surface) return SDL_SetError("meshes require a surface session");
    for (size_t i = 0; meshes && !gpu.half.over && i < mesh_count; ++i)
        if (meshes[i].premultiplied == BLEND_HALF)
            return SDL_SetError("mesh %zu blends at half size, which requires half_layer first", i);
    Instances next;
    if (!instances_open(&next, gpu.device, &(Geometry){
            meshes, mesh_count, vertices, floats, indices, index_count, skins, skin_count, instances, joints,
        }, gpu.shadow != NULL)) return false;
    for (Uint32 i = 0; i < next.mesh_count; ++i) {
        if (open_input(next.meshes[i].joints ? SKINNED : INSTANCED)) continue;
        error("mesh shaders");
        instances_close(&next, gpu.device);
        return false;
    }
    // SDL defers these releases until earlier submissions finish.
    instances_close(&gpu.instances, gpu.device);
    gpu.instances = next;
    gpu.keep_faces = 0;
    return true;
}

bool gpu_instances(const Instance *values, size_t count) {
    if (!instances_replace(&gpu.instances, values, count)) return false;
    gpu.keep_faces = 0;
    return true;
}

bool gpu_patch_instances(Uint32 first, const Instance *values, size_t count) {
    return instances_patch(&gpu.instances, first, values, count);
}

bool gpu_joints(Uint32 first, const float *matrices, size_t floats) {
    return instances_joints(&gpu.instances, first, matrices, floats);
}

bool gpu_visible(const Uint32 *instances, size_t count) {
    return instances_select(&gpu.instances, instances, count);
}

bool gpu_visible_casters(const InstanceCaster *casters, size_t count) {
    return instances_cast(&gpu.instances, casters, count);
}

size_t gpu_error(char *text, size_t len) {
    const char *message = SDL_GetError();
    size_t bytes = SDL_min(SDL_strlen(message), len);
    if (bytes) SDL_memcpy(text, message, bytes);
    return bytes;
}

static Uint32 params_bytes(void) {
    return gpu.target.uniform_vec4s * 4 * sizeof(float);
}

// Take the first way nobody has, of any shader or only of this one. False when there is none.
static bool take_way(const Uint32 *only, Way *way) {
    bool found = false;
    SDL_LockMutex(builders.queue);
    for (size_t i = 0; i < builders.way_count && !found && !SDL_GetAtomicInt(&builders.stop); ++i) {
        if (builders.taken[i] || (only && shader_of(builders.ways[i]) != *only)) continue;
        builders.taken[i] = found = true;
        *way = builders.ways[i];
    }
    SDL_UnlockMutex(builders.queue);
    return found;
}

// Build a way unless it is there. A failure leaves its slot empty, and the first frame that needs it
// tries again and reports why.
static void build_way(Way way) {
    Uint32 fragment = way.shader, place = shader_of(way);
    bool post = way.input >= POST_INPUT;
    int end = (int)way.input - POST_INPUT;
    SDL_LockMutex(builders.opening[place]);
    // Nobody else has a post shader, for it is listed once.
    bool opened = post ? open_post_pipeline(end, fragment, false, COLOR) : open_fragment(fragment);
    SDL_UnlockMutex(builders.opening[place]);
    if (opened && post && builders.window) {
        open_post_pipeline(end, fragment, true, builders.window);
    } else if (opened && !post) {
        int mode = gpu.target.prepass && !way.premultiplied && gpu.whole[fragment] ? DEPTH_EQUAL : DEPTH_LESS;
        SDL_GPUGraphicsPipeline **slot = &gpu.pipeline[way.input][fragment][way.premultiplied][way.cull_back][mode];
        if (!*slot) *slot = main_pipeline((int)way.input, fragment, way.premultiplied, way.cull_back, mode);
    }
    SDL_AddAtomicInt(&builders.left[place], -1);
    SDL_AddAtomicInt(&builders.done, 1);
}

static int SDLCALL build_ways(void *unused) {
    (void)unused;
    Way way;
    while (take_way(NULL, &way)) build_way(way);
    return 0;
}

// Wait until no thread has anything of this shader in its hands. This thread takes what nobody began. It
// takes what shader_of returns.
static void await_shader(Uint32 fragment) {
    if (!builders.count) return;
    Way way;
    while (take_way(&fragment, &way)) build_way(way);
    while (SDL_GetAtomicInt(&builders.left[fragment]) > 0) SDL_DelayNS(200000);
    if ((size_t)SDL_GetAtomicInt(&builders.done) == builders.way_count) builders_join();
}

bool gpu_prepare(const Way *ways, size_t count) {
    if (!gpu.loaded || !gpu.surface || (count && !ways)) return SDL_SetError("prepare requires a surface session");
    for (size_t i = 0; i < count; ++i) {
        Way w = ways[i];
        if (w.input == POST_INPUT + POST || w.input == POST_INPUT + POLISH) {
            bool there = w.input == POST_INPUT + POST ? gpu.target.post : gpu.target.polish;
            if (there && w.shader < POSTS && !w.cull_back && !w.premultiplied) continue;
            return SDL_SetError("no post pipeline is like the one at index %zu", i);
        }
        if (w.shader >= FRAGMENTS || w.input >= INPUTS || w.cull_back > 1 || w.premultiplied >= BLENDS)
            return SDL_SetError("no pipeline is like the one at index %zu", i);
        if (!gpu.vs[w.input]) return SDL_SetError("the pipeline at index %zu draws meshes, but the session has none", i);
        if (w.premultiplied == BLEND_HALF && !gpu.half.over)
            return SDL_SetError("the pipeline at index %zu blends at half size, which requires half_layer first", i);
    }
    builders_join();
    if (!count) return true;
    SDL_SetAtomicInt(&builders.done, 0);
    builders.ways = SDL_malloc(count * sizeof(*ways));
    builders.taken = SDL_calloc(count, sizeof(bool));
    builders.queue = SDL_CreateMutex();
    bool made = builders.ways && builders.taken && builders.queue;
    for (size_t i = 0; made && i < count; ++i) {
        Way way = ways[i];
        // Two threads never build the same pipeline.
        if (way.input < POST_INPUT) way.cull_back = gpu.cull_back || way.cull_back;
        bool listed = false;
        for (size_t k = 0; k < builders.way_count && !listed; ++k)
            listed = SDL_memcmp(&builders.ways[k], &way, sizeof(way)) == 0;
        if (listed) continue;
        builders.ways[builders.way_count++] = way;
        Uint32 place = shader_of(way);
        SDL_AddAtomicInt(&builders.left[place], 1);
        if (!builders.opening[place]) made = (builders.opening[place] = SDL_CreateMutex()) != NULL;
    }
    if (!made) {
        builders_join();
        return error("shader threads");
    }
    // A frame that is neither captured nor waited for skips color. See prepare_window.
    builders.window = gpu.window && gpu.target.fewer_copies
        ? SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window) : SDL_GPU_TEXTUREFORMAT_INVALID;
    // Leave a core to whoever loads meanwhile.
    int threads = SDL_clamp(SDL_GetNumLogicalCPUCores() - 1, 1, (int)SDL_min(MAX_BUILDERS, builders.way_count));
    for (int i = 0; i < threads; ++i) {
        SDL_Thread *thread = SDL_CreateThread(build_ways, "shaders", NULL);
        if (thread) builders.threads[builders.count++] = thread;
    }
    // Without a thread the first frame builds what it needs, as if nobody had asked.
    if (!builders.count) builders_join();
    return true;
}

float gpu_prepared(void) {
    size_t done = (size_t)SDL_GetAtomicInt(&builders.done);
    if (!builders.count || done >= builders.way_count) return 1.0f;
    return (float)done / (float)builders.way_count;
}

bool gpu_shade(Uint32 fragment) {
    if (!gpu.surface || fragment >= FRAGMENTS)
        return SDL_SetError("shade needs a surface session and a shader from 0 to %d", FRAGMENTS - 1);
    gpu.stand_in[0] = fragment + 1;
    return true;
}

bool gpu_stand_in(Uint32 fragment, Uint32 other) {
    if (!gpu.surface || fragment >= FRAGMENTS || other >= FRAGMENTS)
        return SDL_SetError("stand_in needs a surface session and two shaders from 0 to %d", FRAGMENTS - 1);
    gpu.stand_in[fragment] = other + 1;
    return true;
}

bool gpu_finish_with(Uint32 number) {
    if (!gpu.target.post || number >= POSTS)
        return SDL_SetError("finish_with needs a session with post and a shader from 0 to %d", POSTS - 1);
    gpu.ending.shader[POST] = number;
    return true;
}

bool gpu_polish_with(Uint32 number, const float *values, size_t count) {
    if (!gpu.target.polish || number >= POSTS)
        return SDL_SetError("polish_with needs a session with polish and a shader from 0 to %d", POSTS - 1);
    if ((count && !values) || count > POLISH_FLOATS)
        return SDL_SetError("polish_with takes at most %d values", POLISH_FLOATS);
    gpu.ending.shader[POLISH] = number;
    SDL_zeroa(gpu.ending.own);
    if (count) SDL_memcpy(gpu.ending.own, values, count * sizeof(float));
    return true;
}

bool gpu_params(const float *values, size_t count) {
    if (!gpu.surface || !values || count != gpu.target.uniform_vec4s * 4)
        return SDL_SetError("invalid surface session or parameter count");
    SDL_memcpy(gpu.ending.params, values, params_bytes());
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

// Open a solid session with no arrays or a surface session with two or three.
static bool reserve(Uint64 capacity, const Target *target, bool window, SDL_GPUCullMode cull,
                    const TextureArray *arrays, Uint32 array_count) {
    bool surface = array_count != 0;
    Uint32 stride = vertex_size(surface);
    if (gpu.loaded || !target || capacity < 3 || capacity > UINT32_MAX / stride)
        return SDL_SetError("invalid GPU session or capacity");
    if (gpu.device && window != (gpu.window != NULL))
        return SDL_SetError("the unloaded session %s a window", gpu.window ? "has" : "has no");
    Uint32 w = target->width, h = target->height;
    if (!w || !h || w > UINT32_MAX / 4 / h)
        return SDL_SetError("invalid GPU target dimensions");
    if (target->samples != 1 && target->samples != 2 && target->samples != 4)
        return SDL_SetError("GPU target samples must be 1, 2 or 4");
    if (target->post > 1 || (target->post && !surface))
        return SDL_SetError("GPU target post must be 0, or 1 for a surface session");
    if (target->polish > 1 || (target->polish && !target->post))
        return SDL_SetError("GPU target polish must be 0, or 1 with post enabled");
    if (target->prefilter > 1 || (target->prefilter && !target->post))
        return SDL_SetError("GPU target prefilter must be 0, or 1 with post enabled");
    if (target->shadow_size > 2048 || (target->shadow_size && !surface))
        return SDL_SetError("GPU target shadow_size must be 0, or at most 2048 for a surface session");
    if (target->prepass > 1 || (target->prepass && !surface))
        return SDL_SetError("GPU target prepass must be 0, or 1 for a surface session");
    if (target->fewer_copies > 1 || (target->fewer_copies && !surface))
        return SDL_SetError("GPU target fewer_copies must be 0, or 1 for a surface session");
    if (target->uniform_vec4s < MIN_UNIFORM_VEC4S || target->uniform_vec4s > MAX_UNIFORM_VEC4S ||
        (target->uniform_vec4s != MIN_UNIFORM_VEC4S && !surface))
        return SDL_SetError("GPU target uniform_vec4s must be 8, or 8 to 32 for a surface session");
    if (!targets_valid(target)) return false;
    if (!gpu.device) {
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
    }
    gpu.target = *target;
    gpu.surface = surface;
    if (!SDL_GPUTextureSupportsFormat(gpu.device, depth_format(), SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
        SDL_SetError("GPU does not support %s depth", surface ? "D32_FLOAT" : "D16_UNORM");
        goto fail;
    }
    if (!layers_supported(gpu.device, arrays, array_count)) goto fail;
    if (!targets_supported(gpu.device, target, depth_format())) goto fail;
    // A window from an earlier scene keeps its size. Frames scale to fill it.
    if (window && !gpu.window) {
        gpu.window = SDL_CreateWindow("Blood Engine", w, h, 0);
        if (!gpu.window || !SDL_ClaimWindowForGPUDevice(gpu.device, gpu.window)) goto fail;
        gpu.claimed = true;
    } else if (!window && !ensure_download()) goto fail;
    SDL_GPUTextureCreateInfo texture = {
        .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1,
        .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    };
    gpu.color = SDL_CreateGPUTexture(gpu.device, &texture);
    if (!gpu.color) goto fail;
    // Presentation and readback always consume the single-sample color texture. Everything
    // below has the size of the scene.
    ImageSize scene = scene_size(target);
    texture.width = scene.width;
    texture.height = scene.height;
    if (target->post || target->shadow_size) {
        gpu.nearest = SDL_CreateGPUSampler(gpu.device, &(SDL_GPUSamplerCreateInfo){
            .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST,
            .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
            .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        });
        if (!gpu.nearest) goto fail;
    }
    if (target->shadow_size && !open_shadow()) goto fail;
    if (target->post && !open_post(texture)) goto fail;
    texture.sample_count = sample_count(target);
    if (target->samples > 1) {
        texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        for (Uint32 i = 0; i <= target->post; ++i) {
            texture.format = output_format(target, i);
            if (!(gpu.msaa[i] = SDL_CreateGPUTexture(gpu.device, &texture))) goto fail;
        }
    }
    texture.format = depth_format();
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    gpu.depth = SDL_CreateGPUTexture(gpu.device, &texture);
    if (!gpu.depth || !open_shaders(cull, array_count)) goto fail;
    if (!reserve_vertices(&gpu.mesh, (Uint32)capacity, stride)) goto fail;
    gpu.loaded = true;
    return true;
fail:
    error("open");
    discard();
    return false;
}

bool gpu_reserve(Uint64 capacity, const Target *target, bool window) {
    return reserve(capacity, target, window, SDL_GPU_CULLMODE_BACK, NULL, 0);
}

static bool rgba_array(const ImageSize *size, size_t bytes, TextureArray *array) {
    if (!size || !size->width || !size->height || size->width > UINT32_MAX / 4 / size->height ||
        bytes > UINT32_MAX) return false;
    Uint32 layer_bytes = size->width * size->height * 4;
    Uint32 layers = (Uint32)bytes / layer_bytes;
    if (bytes % layer_bytes || layers < 2 || layers > 128) return false;
    *array = (TextureArray){ .size = *size, .layers = layers };
    return true;
}

static bool upload_texture(SDL_GPUTextureSamplerBinding *binding, const SDL_GPUTextureCreateInfo *info,
                           SDL_GPUTransferBuffer *staging, const Uint8 *rgba) {
    binding->texture = SDL_CreateGPUTexture(gpu.device, info);
    if (!binding->texture) return false;
    void *pixels = SDL_MapGPUTransferBuffer(gpu.device, staging, true);
    if (!pixels) return false;
    Uint32 layer_bytes = info->width * info->height * 4;
    SDL_memcpy(pixels, rgba, layer_bytes * info->layer_count_or_depth);
    SDL_UnmapGPUTransferBuffer(gpu.device, staging);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return false;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    // Array layers are separate slices, each with depth one. Keep prior layers intact.
    for (Uint32 layer = 0; layer < info->layer_count_or_depth; ++layer)
        SDL_UploadToGPUTexture(copy,
            &(SDL_GPUTextureTransferInfo){ .transfer_buffer = staging, .offset = layer * layer_bytes },
            &(SDL_GPUTextureRegion){ .texture = binding->texture, .layer = layer, .w = info->width, .h = info->height, .d = 1 },
            false);
    SDL_EndGPUCopyPass(copy);
    if (info->num_levels > 1) SDL_GenerateMipmapsForGPUTexture(cmd, binding->texture);
    return SDL_SubmitGPUCommandBuffer(cmd);
}

// Give the surface arrays one sampler that reaches the smallest level of each.
static bool image_sampler(const SDL_GPUTextureCreateInfo *textures, Uint32 count) {
    Uint32 levels = 1;
    for (Uint32 i = 0; i < count; ++i) levels = SDL_max(levels, textures[i].num_levels);
    // Pick the mip level that the target size needs, so that upscaling has detail to work with.
    float bias = upscales(&gpu.target) ? SDL_logf(gpu.target.scale) / SDL_logf(2) : 0;
    SDL_GPUSampler *sampler = trilinear(levels, SDL_GPU_SAMPLERADDRESSMODE_REPEAT, bias);
    for (Uint32 i = 0; i < count; ++i) gpu.images[i].sampler = sampler;
    return sampler != NULL;
}

static bool surface(Uint64 capacity, const Target *target, bool window, SDL_GPUCullMode cull,
                    const ImageSize *first_size, const Uint8 *first, size_t first_len,
                    const ImageSize *second_size, const Uint8 *second, size_t second_len) {
    TextureArray arrays[2];
    if (!first || !rgba_array(first_size, first_len, &arrays[0]))
        return SDL_SetError("invalid first surface array dimensions or RGBA layer count");
    if (!second || !rgba_array(second_size, second_len, &arrays[1]))
        return SDL_SetError("invalid second surface array dimensions or RGBA layer count");
    if (!reserve(capacity, target, window, cull, arrays, 2)) return false;

    SDL_GPUTextureCreateInfo textures[2] = { layers_info(&arrays[0]), layers_info(&arrays[1]) };
    SDL_GPUTransferBuffer *staging = NULL;
    if (!image_sampler(textures, 2)) goto fail;
    staging = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)SDL_max(first_len, second_len),
    });
    if (!staging) goto fail;
    if (!upload_texture(&gpu.images[0], &textures[0], staging, first) ||
        !upload_texture(&gpu.images[1], &textures[1], staging, second)) goto fail;
    SDL_ReleaseGPUTransferBuffer(gpu.device, staging);
    return true;
fail:
    error("surface");
    if (staging) SDL_ReleaseGPUTransferBuffer(gpu.device, staging);
    discard();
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

static bool blank_picture(void);

bool gpu_surface_layers(Uint64 capacity, const Target *target, bool window, bool cull_back,
                        const TextureArray *arrays, size_t count) {
    if (!layers_valid(arrays, count)) return false;
    if (!reserve(capacity, target, window, cull_back ? SDL_GPU_CULLMODE_BACK : SDL_GPU_CULLMODE_NONE,
                 arrays, (Uint32)count)) return false;
    SDL_GPUTextureCreateInfo info[MAX_ARRAYS];
    SDL_GPUTexture *textures[MAX_ARRAYS];
    for (Uint32 i = 0; i < count; ++i) {
        info[i] = layers_info(&arrays[i]);
        if (!(textures[i] = gpu.images[i].texture = SDL_CreateGPUTexture(gpu.device, &info[i]))) goto fail;
    }
    if (!image_sampler(info, (Uint32)count)) goto fail;
    if (!layers_open(&gpu.layers, gpu.device, arrays, (Uint32)count, textures)) goto fail;
    // A first scene has no earlier picture to show between its layers.
    if (!gpu.picture && !blank_picture()) goto fail;
    return true;
fail:
    error("surface layers");
    discard();
    return false;
}

bool gpu_layer(Uint32 array, Uint32 layer, const Uint8 *data, size_t bytes) {
    return layers_fill(&gpu.layers, gpu.device, array, layer, data, bytes);
}

bool gpu_textures(const ExtraTexture *textures, size_t count) {
    if (!gpu.surface || gpu.textures.count) return SDL_SetError("textures requires a surface session without extra textures");
    if (!textures_open(&gpu.textures, gpu.device, textures, count, gpu.compare != NULL)) return false;
    release_fragments();
    gpu.samplers = FRAGMENT_SLOTS;
    return true;
}

bool gpu_tables(const Uint32 *values, size_t count) {
    if (!gpu.surface || gpu.tables.count) return SDL_SetError("tables requires a surface session without tables");
    if (!tables_open(&gpu.tables, gpu.device, values, count)) return false;
    release_fragments();
    // Vulkan numbers buffers after all samplers, so fix their count to keep the binding.
    gpu.samplers = FRAGMENT_SLOTS;
    return true;
}

bool gpu_table(Uint32 table, Uint32 first, const float *values, size_t count) {
    return tables_patch(&gpu.tables, gpu.device, table, first, values, count);
}

bool gpu_table_words(Uint32 table, Uint32 first, const Uint32 *values, size_t count) {
    return tables_patch(&gpu.tables, gpu.device, table, first, values, count);
}

bool gpu_texture_layer(Uint32 texture, Uint32 layer, const Uint8 *data, size_t bytes) {
    return textures_fill(&gpu.textures, gpu.device, texture, layer, data, bytes);
}

// Swap the depth buffer for one that later passes can read. SDL cannot read or resolve one with
// several samples, so make another from the source that the caller named.
static bool readable_depth(void) {
    if (gpu.depth_read) return true;
    ImageSize size = scene_size(&gpu.target);
    if (gpu.target.samples != 1) {
        if (gpu.distance.source.near_plane == 0)
            return SDL_SetError("reading the scene's depth requires samples: 1, or depth_source first");
        return gpu.depth_read = distance_open(&gpu.distance, gpu.device, size.width, size.height);
    }
    SDL_GPUTextureUsageFlags usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (!SDL_GPUTextureSupportsFormat(gpu.device, SURFACE_DEPTH, SDL_GPU_TEXTURETYPE_2D, usage))
        return SDL_SetError("GPU cannot read D32_FLOAT depth");
    SDL_GPUTexture *depth = SDL_CreateGPUTexture(gpu.device, &(SDL_GPUTextureCreateInfo){
        .width = size.width, .height = size.height, .layer_count_or_depth = 1, .num_levels = 1,
        .format = SURFACE_DEPTH, .usage = usage,
    });
    if (!depth) return false;
    SDL_ReleaseGPUTexture(gpu.device, gpu.depth);
    gpu.depth = depth;
    return gpu.depth_read = true;
}

static SDL_GPUTexture *scene_depth(void) { return gpu.distance.depth ? gpu.distance.depth : gpu.depth; }

// How the pixels of scene_depth average samples, or NULL when they are exact.
static const DepthSource *averaged_depth(void) { return gpu.distance.depth ? &gpu.distance.source : NULL; }

bool gpu_depth_source(const DepthSource *source) {
    if (!gpu.surface || !gpu.target.post) return SDL_SetError("depth_source requires a surface session with post: 1");
    if (source->channel > 3 || source->linear > 1)
        return SDL_SetError("depth_source channel must be 0 to 3 and linear 0 or 1");
    if (!output_holds_distance(&gpu.target, source->channel))
        return SDL_SetError("depth_source channel %u of this second_format cannot hold a distance", source->channel);
    float near_plane = source->near_plane, far_plane = source->far_plane;
    if (!(near_plane > 0) || SDL_isinff(near_plane) || SDL_isinff(far_plane) || !(far_plane == 0 || far_plane > near_plane))
        return SDL_SetError("depth_source near must be above 0, and far above near or 0");
    gpu.distance.source = *source;
    return true;
}

bool gpu_half_layer(float edge) {
    if (!gpu.surface || gpu.half.over) return SDL_SetError("half_layer requires a surface session without one");
    if (!(edge > 0 && edge <= 1)) return SDL_SetError("half_layer edge must be above 0 and at most 1");
    if (!readable_depth()) return false;
    ImageSize size = scene_size(&gpu.target);
    return half_open(&gpu.half, gpu.device, size.width, size.height, output_format(&gpu.target, 0), edge);
}

static PassInputs pass_inputs(void) {
    bool post = gpu.target.post;
    return (PassInputs){
        .scene = { post ? gpu.scene[0].texture : gpu.color, post ? gpu.scene[1].texture : NULL,
                   gpu.depth_read ? scene_depth() : NULL, gpu.shadow },
        .textures = &gpu.textures, .tables = &gpu.tables, .params = gpu.ending.params, .params_bytes = params_bytes(),
    };
}

bool gpu_pass(const char *name, size_t length, const Pass *pass, const Uint32 *inputs, size_t input_count,
              const Output *outputs, size_t output_count) {
    if (!gpu.surface) return SDL_SetError("pass requires a surface session");
    // The name becomes part of a path.
    char copy[64] = { 0 };
    bool good = name && length && length < sizeof(copy);
    for (size_t i = 0; good && i < length; ++i) {
        copy[i] = name[i];
        good = SDL_isalnum((unsigned char)name[i]) || name[i] == '_' || name[i] == '-';
    }
    if (!good) return SDL_SetError("a pass name must have 1 to 63 letters, digits, _ or -");
    for (size_t i = 0; pass->after == 1 && i < input_count; ++i)
        if (inputs[i] == SCENE_DEPTH && !readable_depth()) return false;
    PassInputs available = pass_inputs();
    return passes_add(&gpu.passes, gpu.device, copy, pass, &available, inputs, input_count, outputs, output_count);
}

bool gpu_pass_params(Uint32 pass, const float *values, size_t count) {
    return passes_params(&gpu.passes, pass, values, count);
}

bool gpu_run(Uint32 pass) { return passes_want(&gpu.passes, pass); }

// Open the overlay with empty sheets, one texture array layer each.
static bool open_sheets(const ImageSize *size, Uint32 sheets, Uint64 capacity) {
    Overlay overlay = { .size = *size, .sheets = sheets };
    overlay.pipeline = overlay_pipeline(COLOR);
    if (!overlay.pipeline || !reserve_vertices(&overlay.mesh, (Uint32)capacity, sizeof(OverlayVertex))) goto fail;
    overlay.atlas.sampler = SDL_CreateGPUSampler(gpu.device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    });
    if (!overlay.atlas.sampler) goto fail;
    overlay.atlas.texture = SDL_CreateGPUTexture(gpu.device, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D_ARRAY, .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = size->width, .height = size->height, .layer_count_or_depth = sheets, .num_levels = 1,
    });
    if (!overlay.atlas.texture) goto fail;
    gpu.overlay = overlay;
    return true;
fail:
    error("overlay sheets");
    release_overlay(&overlay);
    return false;
}

static bool fill_sheet(Uint32 sheet, const Uint8 *rgba, size_t len) {
    SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)len,
    });
    void *pixels = staging ? SDL_MapGPUTransferBuffer(gpu.device, staging, false) : NULL;
    SDL_GPUCommandBuffer *cmd = NULL;
    if (pixels) {
        SDL_memcpy(pixels, rgba, len);
        SDL_UnmapGPUTransferBuffer(gpu.device, staging);
        cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    }
    bool done = false;
    if (cmd) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUTexture(copy, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = staging },
            &(SDL_GPUTextureRegion){
                .texture = gpu.overlay.atlas.texture, .layer = sheet,
                .w = gpu.overlay.size.width, .h = gpu.overlay.size.height, .d = 1,
            }, false);
        SDL_EndGPUCopyPass(copy);
        done = SDL_SubmitGPUCommandBuffer(cmd);
    }
    if (!done) error("overlay sheet");
    if (staging) SDL_ReleaseGPUTransferBuffer(gpu.device, staging);
    if (done) gpu.overlay.filled |= 1u << sheet;
    return done;
}

static bool overlay_valid(const ImageSize *size, Uint64 capacity) {
    if (!gpu.surface || gpu.overlay.pipeline || capacity < 3 || capacity > UINT32_MAX / sizeof(OverlayVertex))
        return SDL_SetError("invalid overlay session or capacity");
    if (!size || !size->width || !size->height || size->width > 4096 || size->height > 4096)
        return SDL_SetError("overlay images must be 1 to 4096 pixels on each side");
    return true;
}

bool gpu_atlas(const ImageSize *size, const Uint8 *rgba, size_t len, Uint64 capacity) {
    if (!overlay_valid(size, capacity)) return false;
    if (!rgba || len != (size_t)size->width * size->height * 4)
        return SDL_SetError("invalid overlay atlas RGBA byte count");
    if (!open_sheets(size, 1, capacity)) return false;
    if (fill_sheet(0, rgba, len)) return true;
    release_overlay(&gpu.overlay);
    SDL_zero(gpu.overlay);
    return false;
}

bool gpu_overlay_sheets(const ImageSize *size, Uint32 sheets, Uint64 capacity) {
    if (!overlay_valid(size, capacity)) return false;
    if (!sheets || sheets > MAX_SHEETS) return SDL_SetError("overlay sheets must be 1 to %d", MAX_SHEETS);
    if (!open_sheets(size, sheets, capacity)) return false;
    gpu.overlay.stays = true;
    return true;
}

bool gpu_overlay_sheet(Uint32 sheet, const Uint8 *rgba, size_t len) {
    if (!gpu.overlay.stays) return SDL_SetError("overlay_sheet requires overlay_sheets");
    if (sheet >= gpu.overlay.sheets) return SDL_SetError("there is no overlay sheet %u of %u", sheet, gpu.overlay.sheets);
    if (!rgba || len != (size_t)gpu.overlay.size.width * gpu.overlay.size.height * 4)
        return SDL_SetError("invalid overlay sheet RGBA byte count");
    return fill_sheet(sheet, rgba, len);
}

bool gpu_overlay(const OverlayVertex *vertices, size_t count) {
    VertexBuffer *mesh = &gpu.overlay.mesh;
    if (!gpu.overlay.pipeline || !gpu.surface) return SDL_SetError("overlay requires a surface with an atlas or sheets");
    for (size_t i = 0; vertices && i < count; ++i)
        if (vertices[i].sheet >= gpu.overlay.sheets || !(gpu.overlay.filled >> vertices[i].sheet & 1))
            return SDL_SetError("overlay sheet %u is not there or empty", vertices[i].sheet);
    if (count % 3) return SDL_SetError("invalid GPU vertex list");
    if (!gpu.target.fewer_copies) return replace_vertices(mesh, vertices, count, sizeof(OverlayVertex));
    if ((count && !vertices) || count > mesh->capacity) return SDL_SetError("invalid GPU vertex list");
    if (count) {
        // Earlier submissions can still read the staging buffer, so always cycle it.
        void *p = SDL_MapGPUTransferBuffer(gpu.device, mesh->upload, true);
        if (!p) return error("map overlay");
        SDL_memcpy(p, vertices, count * sizeof(OverlayVertex));
        SDL_UnmapGPUTransferBuffer(gpu.device, mesh->upload);
    }
    gpu.overlay.waiting = count != 0;
    mesh->count = (Uint32)count;
    return true;
}

bool gpu_open(const Vertex *vertices, size_t count, const Target *target, bool window) {
    if (!vertices || count % 3) return SDL_SetError("invalid vertex list");
    if (!gpu_reserve(count, target, window)) return false;
    if (gpu_update(vertices, count)) return true;
    discard();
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
    { SDL_SCANCODE_J, 1048576 }, { SDL_SCANCODE_T, 2097152 }, { SDL_SCANCODE_P, 4194304 },
    { SDL_SCANCODE_1, 8388608 }, { SDL_SCANCODE_2, 16777216 },
    { SDL_SCANCODE_3, 33554432 }, { SDL_SCANCODE_4, 67108864 },
    { SDL_SCANCODE_TAB, 536870912 },
};

enum { MOUSE_PRIMARY = 131072, MOUSE_SECONDARY = 262144 };
enum { MOUSE_WHEEL_UP = 134217728, MOUSE_WHEEL_DOWN = 268435456 };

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

// Pure translation from an SDL_SCANCODE_COUNT state array to key masks. Shared with the probe.
Uint32 gpu_held_keys(const bool *held) {
    Uint32 mask = 0;
    for (size_t i = 0; i < SDL_arraysize(keys); ++i)
        if (held[keys[i].code]) mask |= keys[i].mask;
    return mask;
}

static Uint8 poll_events(bool escape_closes) {
    if (!gpu.window) return 0;
    bool relative = SDL_GetWindowRelativeMouseMode(gpu.window);
    gpu.dx = gpu.dy = 0;
    gpu.pressed = 0;
    SDL_Event e;
    bool close = false, toggle = false;
    controls_begin();
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) close = true;
        if (controls_pad_event(&e) || SDL_GetWindowFromEvent(&e) != gpu.window) continue;
        controls_event(&e);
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
        if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            float y = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
            if (gpu.wheel * y < 0) gpu.wheel = 0; // Reversing starts a new step.
            gpu.wheel += y;
            if (gpu.wheel >= 1) gpu.pressed |= MOUSE_WHEEL_UP;
            if (gpu.wheel <= -1) gpu.pressed |= MOUSE_WHEEL_DOWN;
            gpu.wheel = SDL_fmodf(gpu.wheel, 1);
        }
        if (e.type != SDL_EVENT_KEY_DOWN || e.key.repeat) continue;
        for (size_t i = 0; i < SDL_arraysize(keys); ++i)
            if (keys[i].code == e.key.scancode) gpu.pressed |= keys[i].mask;
        if (escape_closes && e.key.key == SDLK_ESCAPE) close = true;
        if (e.key.key == SDLK_SPACE) toggle = !toggle;
    }
    controls_end(gpu.window, gpu.target.width ? gpu.target.width : 1, gpu.target.height ? gpu.target.height : 1);
    gpu.keys = gpu_held_keys(SDL_GetKeyboardState(NULL));
    if (SDL_GetKeyboardFocus() != gpu.window) {
        gpu.dx = gpu.dy = 0;
    } else {
        SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);
        if (buttons & SDL_BUTTON_LMASK) gpu.keys |= MOUSE_PRIMARY;
        if (buttons & SDL_BUTTON_RMASK) gpu.keys |= MOUSE_SECONDARY;
    }
    return close ? 1 : toggle ? 2 : 0;
}

// The window itself. Each call asks the desktop, which may refuse, and waits for its answer.
bool gpu_title(const Uint8 *utf8, size_t len) {
    char name[256];
    if (!gpu.window || len >= sizeof(name)) return SDL_SetError("a title needs a window and at most 255 bytes");
    if (len) SDL_memcpy(name, utf8, len);
    name[len] = 0;
    return SDL_SetWindowTitle(gpu.window, name);
}

bool gpu_typing(bool enabled) {
    if (!gpu.window) return SDL_SetError("typing requires a window");
    return enabled ? SDL_StartTextInput(gpu.window) : SDL_StopTextInput(gpu.window);
}

bool gpu_window(const ImageSize *size, bool fullscreen) {
    if (!gpu.window) return SDL_SetError("there is no window");
    if (!size || !size->width || !size->height || size->width > 16384 || size->height > 16384)
        return SDL_SetError("invalid window size");
    if (!SDL_SetWindowFullscreen(gpu.window, fullscreen)) return false;
    SDL_SyncWindow(gpu.window);
    if (!fullscreen) {
        // The size is in frame pixels. A desktop with scaling counts windows in larger units.
        float density = SDL_max(SDL_GetWindowPixelDensity(gpu.window), 0.1f);
        if (!SDL_SetWindowSize(gpu.window, (int)(size->width / density + 0.5f), (int)(size->height / density + 0.5f))) return false;
        SDL_SyncWindow(gpu.window);
    }
    return true;
}

static Uint32 pack_size(int w, int h) {
    return w > 0 && h > 0 && w < 65536 && h < 65536 ? (Uint32)w << 16 | (Uint32)h : 0;
}

Uint32 gpu_window_size(void) {
    int w = 0, h = 0;
    return gpu.window && SDL_GetWindowSizeInPixels(gpu.window, &w, &h) ? pack_size(w, h) : 0;
}

Uint32 gpu_display_size(void) {
    const SDL_DisplayMode *mode = gpu.window ? SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(gpu.window)) : NULL;
    if (!mode) return 0;
    float density = mode->pixel_density > 0 ? mode->pixel_density : 1;
    return pack_size((int)(mode->w * density + 0.5f), (int)(mode->h * density + 0.5f));
}

Uint8 gpu_poll(void) { return poll_events(true); }
Uint8 gpu_poll_input(void) { return poll_events(false); }

// Submit cmd, wait for it and copy the w by h RGBA8 image out as RGB24.
static bool readback(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *image, SDL_GPUTransferBuffer *download,
                     Uint32 w, Uint32 h, Uint8 *rgb) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_DownloadFromGPUTexture(copy,
        &(SDL_GPUTextureRegion){ .texture = image, .w = w, .h = h, .d = 1 },
        &(SDL_GPUTextureTransferInfo){ .transfer_buffer = download });
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return error("submit");
    bool done = SDL_WaitForGPUFences(gpu.device, true, &fence, 1);
    SDL_ReleaseGPUFence(gpu.device, fence);
    if (!done) return error("wait");
    const Uint8 *rgba = SDL_MapGPUTransferBuffer(gpu.device, download, false);
    if (!rgba) return error("download");
    // Clang vectorizes these byte copies but not a 3-byte SDL_memcpy per pixel.
    for (Uint32 i = 0; i < w * h; ++i) {
        rgb[3*i] = rgba[4*i];
        rgb[3*i + 1] = rgba[4*i + 1];
        rgb[3*i + 2] = rgba[4*i + 2];
    }
    SDL_UnmapGPUTransferBuffer(gpu.device, download);
    return true;
}

// The desktop says that nobody can see the window. Not every desktop says so.
static bool out_of_sight(void) {
    const SDL_WindowFlags unseen = SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED;
    return gpu.window && (SDL_GetWindowFlags(gpu.window) & unseen) != 0;
}

bool gpu_in_sight(void) { return !out_of_sight(); }

// With vsync a desktop holds a frame until it can show it, which for a covered window is never. Vulkan on Wayland
// then waits inside the submission, so acquiring without waiting does not help. A mailbox takes every frame at once.
bool gpu_keep_pace(bool enabled) {
    if (!gpu.window) return SDL_SetError("keep_pace requires a window");
    if (gpu.keep_pace == enabled) return true;
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (enabled && SDL_WindowSupportsGPUPresentMode(gpu.device, gpu.window, SDL_GPU_PRESENTMODE_MAILBOX))
        mode = SDL_GPU_PRESENTMODE_MAILBOX;
    if (!SDL_SetGPUSwapchainParameters(gpu.device, gpu.window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode))
        return error("present mode");
    gpu.keep_pace = enabled;
    return true;
}

// Acquire this frame's window texture. NULL without a window, while it is minimized, or with
// keep_pace while it is out of sight.
static bool acquire_swapchain(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture **swap, Uint32 *w, Uint32 *h) {
    *swap = NULL;
    if (gpu.keep_pace && out_of_sight()) return true;
    if (!gpu.window || SDL_WaitAndAcquireGPUSwapchainTexture(cmd, gpu.window, swap, w, h)) return true;
    error("swapchain");
    SDL_CancelGPUCommandBuffer(cmd);
    return false;
}

// Scale a whole RGBA8 image into the window. A window of another shape gets black bars.
static void present(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *image, Uint32 width, Uint32 height,
                    SDL_GPUTexture *swap, Uint32 w, Uint32 h) {
    SDL_Rect at = fit_frame(width, height, w, h);
    SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
        .source = { .texture = image, .w = width, .h = height },
        .destination = { .texture = swap, .x = (Uint32)at.x, .y = (Uint32)at.y, .w = (Uint32)at.w, .h = (Uint32)at.h },
        .load_op = SDL_GPU_LOADOP_CLEAR, .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_LINEAR,
    });
}

// The shader that draws whatever asks for this one.
static Uint32 drawn_with(Uint32 fragment) {
    return gpu.stand_in[fragment] ? gpu.stand_in[fragment] - 1 : fragment;
}

// Loaded shaders only: the pre-pass takes opaque triangles whose shader fills every pixel. `fragment` is
// what drawn_with returned.
static int depth_mode(Uint32 fragment, bool premultiplied, bool depth) {
    if (!depth) return DEPTH_OFF;
    return gpu.target.prepass && !premultiplied && gpu.whole[fragment] ? DEPTH_EQUAL : DEPTH_LESS;
}

// The slot of a combination. It stays empty until ensure_pipeline fills it.
static SDL_GPUGraphicsPipeline **pipeline_slot(int input, Uint32 fragment, Uint32 blend, bool cull_back, bool depth) {
    Uint32 used = drawn_with(fragment);
    return &gpu.pipeline[input][used][blend][gpu.cull_back || cull_back][depth_mode(used, blend, depth)];
}

static bool ensure_pipeline(int input, Uint32 fragment, Uint32 blend, bool cull_back, bool depth) {
    Uint32 used = drawn_with(fragment);
    await_shader(used);
    if (!open_fragment(used)) return false;
    bool cull = gpu.cull_back || cull_back;
    int mode = depth_mode(used, blend, depth);
    if (mode == DEPTH_EQUAL && !gpu.prepass[input][cull] &&
        !(gpu.prepass[input][cull] = prepass_pipeline(input, cull))) return false;
    SDL_GPUGraphicsPipeline **slot = pipeline_slot(input, fragment, blend, cull_back, depth);
    if (!*slot) *slot = main_pipeline(input, used, blend, cull, mode);
    return *slot != NULL;
}

// The pre-pass pipeline of a combination, or NULL when it stays out.
static SDL_GPUGraphicsPipeline *first_pipeline(int input, Uint32 fragment, bool premultiplied, bool cull_back) {
    return depth_mode(drawn_with(fragment), premultiplied, true) == DEPTH_EQUAL ? gpu.prepass[input][gpu.cull_back || cull_back] : NULL;
}

static SDL_GPUGraphicsPipeline *mesh_pipeline(Mesh m, bool depth, bool prepass) {
    int input = m.joints ? SKINNED : INSTANCED;
    return prepass ? first_pipeline(input, m.shader, m.premultiplied, m.cull_back)
                   : *pipeline_slot(input, m.shader, m.premultiplied, m.cull_back, depth);
}

// Draw one list of instances. Shadow faces ignore the depth, culling and blend choices.
static void draw_instances(SDL_GPURenderPass *pass, int list, bool depth, bool prepass) {
    const Instances *s = &gpu.instances;
    Uint32 first = list ? s->batch_end[list - 1] : 0, end = s->batch_end[list];
    if (first == end) return;
    SDL_BindGPUVertexBuffers(pass, 0, (SDL_GPUBufferBinding[]){
        { .buffer = s->vertices }, { .buffer = s->order.buffer }, { .buffer = s->skins },
    }, s->skins ? 3 : 2);
    SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ .buffer = s->indices }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_BindGPUVertexStorageBuffers(pass, 0,
        (SDL_GPUBuffer *[]){ s->instances.buffer, s->joints.buffer }, s->joints.buffer ? 2 : 1);
    SDL_GPUGraphicsPipeline *bound = NULL;
    for (Uint32 i = first; i < end; ++i) {
        Batch b = s->batches[i];
        Mesh m = s->meshes[b.mesh];
        SDL_GPUGraphicsPipeline *next = list < DRAW_FACES ? mesh_pipeline(m, depth, prepass)
                                                          : gpu.shadow_pipeline[m.joints ? SKINNED : INSTANCED];
        if (!next) continue;
        if (next != bound) SDL_BindGPUGraphicsPipeline(pass, bound = next);
        SDL_DrawGPUIndexedPrimitives(pass, m.index_count, b.count, m.first_index, (Sint32)m.first_vertex, b.first);
    }
}

static void bind_list(SDL_GPURenderPass *pass) {
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = gpu.mesh.vertices }, 1);
    if (gpu.corners.buffer)
        SDL_BindGPUIndexBuffer(pass, &(SDL_GPUBufferBinding){ .buffer = gpu.corners.buffer }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
}

static void draw_list(SDL_GPURenderPass *pass, Uint32 first, Uint32 count) {
    if (gpu.corners.buffer) SDL_DrawGPUIndexedPrimitives(pass, count, 1, first, 0, 0);
    else SDL_DrawGPUPrimitives(pass, count, 1, first, 0);
}

static SDL_GPURenderPass *begin_shadow(SDL_GPUCommandBuffer *cmd, bool keep) {
    if (gpu.target.shadow_format == SHADOW_D16)
        return SDL_BeginGPURenderPass(cmd, NULL, 0, &(SDL_GPUDepthStencilTargetInfo){
            .texture = gpu.shadow, .clear_depth = 1,
            .load_op = keep ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
        });
    return SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
        .texture = gpu.shadow, .clear_color = { 1, 1, 1, 1 },
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
    }, 1, &(SDL_GPUDepthStencilTargetInfo){
        .texture = gpu.shadow_depth, .clear_depth = 1,
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
    });
}

// Draw each face into its atlas cell, left to right from the top row. Depth is cleared
// once because the cells do not overlap. Kept faces need their cells left alone.
static void draw_shadow(SDL_GPUCommandBuffer *cmd) {
    Uint32 kept = gpu.keep_faces & gpu.drawn_faces;
    if (kept == (1u << SHADOW_FACES) - 1) return;
    SDL_GPURenderPass *pass = begin_shadow(cmd, kept != 0);
    if (kept || gpu.casters.count || gpu.instances.caster_count) {
        // The face float4 follows the configured block, not its maximum size.
        float uniforms[(MAX_UNIFORM_VEC4S + 1) * 4] = { 0 };
        SDL_memcpy(uniforms, gpu.ending.params, params_bytes());
        float *face_index = uniforms + gpu.target.uniform_vec4s * 4;
        int size = (int)gpu.target.shadow_size;
        for (int face = 0; face < SHADOW_FACES; ++face) {
            if (kept >> face & 1) continue;
            SDL_Rect cell = { face % SHADOW_COLUMNS * size, face / SHADOW_COLUMNS * size, size, size };
            SDL_SetGPUViewport(pass, &(SDL_GPUViewport){
                .x = (float)cell.x, .y = (float)cell.y, .w = (float)size, .h = (float)size, .max_depth = 1,
            });
            SDL_SetGPUScissor(pass, &cell);
            if (kept) {
                SDL_BindGPUGraphicsPipeline(pass, gpu.clear_face);
                SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
            }
            *face_index = (float)face;
            SDL_PushGPUVertexUniformData(cmd, 0, uniforms, params_bytes() + 4 * sizeof(float));
            if (gpu.casters.count) {
                SDL_BindGPUGraphicsPipeline(pass, gpu.shadow_pipeline[LIST]);
                bind_list(pass);
            }
            for (size_t i = 0; i < gpu.casters.count; ++i) {
                Caster s = ((const Caster *)gpu.casters.items)[i];
                if (s.faces >> face & 1) draw_list(pass, s.first, s.count);
            }
            draw_instances(pass, DRAW_FACES + face, true, false);
        }
    }
    SDL_EndGPURenderPass(pass);
}

// Bind the optional inputs of surface.frag and post.frag. Call it before the session's own
// samplers, which replace the fillers in slots 2 and 3.
static void bind_extras(SDL_GPURenderPass *pass) {
    if (gpu.samplers == FRAGMENT_SLOTS) textures_bind(&gpu.textures, pass, &gpu.images[0]);
    if (gpu.tables.count) SDL_BindGPUFragmentStorageBuffers(pass, 0, gpu.tables.buffers, gpu.tables.count);
}

// Begin a pass that fills output from the images. Uniforms go to fragment slot 0.
static SDL_GPURenderPass *begin_post(SDL_GPUCommandBuffer *cmd, SDL_GPUGraphicsPipeline *pipeline, SDL_GPUTexture *output,
                      const SDL_GPUTextureSamplerBinding *images, Uint32 samplers, const void *uniforms, Uint32 bytes) {
    // Clear so that a discarded or uncovered pixel stays repeatable.
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
        .texture = output, .clear_color = { 0, 0, 0, 1 },
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
    }, 1, NULL);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    bind_extras(pass);
    SDL_BindGPUFragmentSamplers(pass, 0, images, samplers);
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, bytes);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    return pass;
}

static void draw_prefilter(SDL_GPUCommandBuffer *cmd) {
    SDL_GPUTexture *pyramid = gpu.scene[2].texture;
    SDL_EndGPURenderPass(begin_post(cmd, gpu.prefilter, pyramid, gpu.scene, 2, gpu.ending.params, params_bytes()));
    ImageSize size = gpu.prefilter_size;
#ifdef SDL_PLATFORM_MACOS
    if (size.width > 1 || size.height > 1) SDL_GenerateMipmapsForGPUTexture(cmd, pyramid);
#else
    // SDL 3.4.22 Vulkan can blit a zero-sized short side when generating rectangular mips.
    SDL_GPUBlitRegion src = { .texture = pyramid, .w = size.width, .h = size.height };
    while (src.w > 1 || src.h > 1) {
        SDL_GPUBlitRegion dst = {
            .texture = pyramid, .mip_level = src.mip_level + 1,
            .w = SDL_max(1u, src.w / 2), .h = SDL_max(1u, src.h / 2),
        };
        SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
            .source = src, .destination = dst, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_LINEAR,
        });
        src = dst;
    }
#endif
}

// Bring the resolved scene to the target size in two passes.
static void draw_upscale(SDL_GPUCommandBuffer *cmd) {
    const float uniforms[4] = {
        (float)gpu.target.width, (float)gpu.target.height, gpu.target.sharpness,
        output_format(&gpu.target, 0) == SDL_GPU_TEXTUREFORMAT_R11G11B10_UFLOAT,
    };
    const SDL_GPUTextureSamplerBinding blurred = { .texture = gpu.upscaled[0], .sampler = gpu.nearest };
    SDL_EndGPURenderPass(begin_post(cmd, gpu.upscale[0], gpu.upscaled[0], &gpu.scene[0], 1, uniforms, sizeof(uniforms)));
    SDL_EndGPURenderPass(begin_post(cmd, gpu.upscale[1], gpu.upscaled[1], &blurred, 1, uniforms, sizeof(uniforms)));
}

static SDL_GPUGraphicsPipeline *span_pipeline(Span s, bool depth, bool prepass) {
    return prepass ? first_pipeline(LIST, s.shader, s.premultiplied, s.cull_back)
                   : *pipeline_slot(LIST, s.shader, s.premultiplied, s.cull_back, depth);
}

// What to draw into: depth alone, the main pass, or the half-size layer.
enum { INTO_DEPTH, INTO_MAIN, INTO_HALF };

static void draw_spans(SDL_GPURenderPass *pass, const Span *spans, size_t count, bool depth, int into) {
    if (!count) return;
    bind_list(pass);
    SDL_GPUGraphicsPipeline *bound = NULL;
    for (size_t i = 0; i < count; ++i) {
        if ((spans[i].premultiplied == BLEND_HALF) != (into == INTO_HALF)) continue;
        SDL_GPUGraphicsPipeline *next = span_pipeline(spans[i], depth, into == INTO_DEPTH);
        if (!next) continue;
        if (next != bound) SDL_BindGPUGraphicsPipeline(pass, bound = next);
        draw_list(pass, spans[i].first, spans[i].count);
    }
}

// Bind everything the surface shaders read, for one render pass.
static void bind_surface(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass) {
    if (gpu.surface) {
        bind_extras(pass);
        SDL_BindGPUFragmentSamplers(pass, 0, gpu.images, 2);
        if (gpu.shadow)
            SDL_BindGPUFragmentSamplers(pass, 2,
                &(SDL_GPUTextureSamplerBinding){ .texture = gpu.shadow, .sampler = gpu.nearest }, 1);
        if (gpu.images[2].texture) {
            // Shaders of a session without shadows ignore slot 2, but every slot needs a texture.
            if (!gpu.shadow) SDL_BindGPUFragmentSamplers(pass, 2, &gpu.images[2], 1);
            SDL_BindGPUFragmentSamplers(pass, 3, &gpu.images[2], 1);
        }
        if (gpu.compare)
            SDL_BindGPUFragmentSamplers(pass, COMPARE_SLOT,
                &(SDL_GPUTextureSamplerBinding){ .texture = gpu.shadow, .sampler = gpu.compare }, 1);
        SDL_PushGPUVertexUniformData(cmd, 0, gpu.ending.params, params_bytes());
        SDL_PushGPUFragmentUniformData(cmd, 0, gpu.ending.params, params_bytes());
    }
}

static void draw_main(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, bool depth) {
    Span all = { .count = list_length() };
    const Span *spans = gpu.use_spans ? gpu.spans.items : &all;
    size_t count = gpu.use_spans ? gpu.spans.count : gpu.mesh.count != 0;
    bind_surface(cmd, pass);
    // Opaque instances must land before the first span that blends over them.
    size_t blended = 0;
    while (blended < count && spans[blended].premultiplied != BLEND_FULL) ++blended;
    if (depth && gpu.target.prepass) {
        // Any list can hold opaque triangles, also after the first blended ones.
        draw_spans(pass, spans, count, depth, INTO_DEPTH);
        draw_instances(pass, DRAW_OPAQUE, depth, true);
        draw_instances(pass, DRAW_BLENDED, depth, true);
    }
    draw_spans(pass, spans, blended, depth, INTO_MAIN);
    draw_instances(pass, DRAW_OPAQUE, depth, false);
    draw_spans(pass, spans + blended, count - blended, depth, INTO_MAIN);
    draw_instances(pass, DRAW_BLENDED, depth, false);
}

// Whether this frame draws anything into the half-size layer.
static bool half_visible(void) {
    if (gpu.instances.batch_end[DRAW_HALF] > gpu.instances.batch_end[DRAW_BLENDED]) return true;
    const Span *spans = gpu.spans.items;
    for (size_t i = 0; gpu.half.over && gpu.use_spans && i < gpu.spans.count; ++i)
        if (spans[i].premultiplied == BLEND_HALF) return true;
    return false;
}

// Draw the half-size layer over the finished main pass.
static void draw_half(SDL_GPUCommandBuffer *cmd, bool depth) {
    SDL_GPURenderPass *pass = half_begin(&gpu.half, cmd, scene_depth(), averaged_depth());
    bind_surface(cmd, pass);
    draw_spans(pass, gpu.spans.items, gpu.use_spans ? gpu.spans.count : 0, depth, INTO_HALF);
    draw_instances(pass, DRAW_HALF, depth, false);
    SDL_EndGPURenderPass(pass);
    half_over(&gpu.half, cmd, gpu.target.post ? gpu.scene[0].texture : gpu.color, scene_depth(), averaged_depth());
}

// Have the pipelines of the passes after the scene before a frame ends with them.
static bool ensure_post(const Ending *ending, bool window, SDL_GPUTextureFormat format) {
    for (int end = 0; end < (int)(gpu.target.post + gpu.target.polish); ++end) {
        await_shader(end_place(end, ending->shader[end]));
        if (!open_post_pipeline(end, ending->shader[end], window, format)) return false;
    }
    return true;
}

// Whether the scene is loaded and has something to draw. Otherwise SDL_GetError names what is missing.
static bool drawable(void) {
    if (!layers_complete(&gpu.layers) || !textures_complete(&gpu.textures)) return false;
    return gpu.mesh.count || gpu.instances.meshes || SDL_SetError("a frame requires an uploaded list or meshes");
}

// Create the pipelines that this frame draws with and stage its uploads.
static bool prepare_frame(bool depth) {
    gpu.ending.overlay = gpu.overlay.mesh.count;
    layers_trim(&gpu.layers, gpu.device);
    textures_trim(&gpu.textures, gpu.device);
    // Keep completed pipelines on failure so a retry builds only missing modes.
    const Span whole = { 0 };
    const Span *spans = gpu.use_spans ? gpu.spans.items : &whole;
    for (size_t i = 0, count = gpu.use_spans ? gpu.spans.count : gpu.mesh.count != 0; i < count; ++i)
        if (!ensure_pipeline(LIST, spans[i].shader, spans[i].premultiplied, spans[i].cull_back, depth))
            return error("main pipeline");
    if (!ensure_post(&gpu.ending, false, COLOR)) return error("post pipeline");
    if (!instances_stage(&gpu.instances, gpu.device)) return error("map instances");
    for (Uint32 i = 0; i < gpu.instances.batch_end[DRAW_HALF]; ++i) {
        Mesh m = gpu.instances.meshes[gpu.instances.batches[i].mesh];
        if (!ensure_pipeline(m.joints ? SKINNED : INSTANCED, m.shader, m.premultiplied, m.cull_back, depth))
            return error("instance pipeline");
    }
    if (!uploads_stage(&gpu.patches, gpu.device)) return error("map patches");
    return true;
}

// Create the pipelines that draw straight into the window's image format.
static bool prepare_window(void) {
    SDL_GPUTextureFormat format = SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window);
    if (!ensure_post(&gpu.ending, true, format)) return error("window pipeline");
    if (gpu.overlay.pipeline && !gpu.overlay.window_pipeline &&
        !(gpu.overlay.window_pipeline = overlay_pipeline(format))) return error("window pipeline");
    return true;
}

// Record one copy pass for everything that waits.
static void copy_waiting(SDL_GPUCommandBuffer *cmd) {
    SDL_GPUCopyPass *pass = NULL;
    if (gpu.patches.count) {
        pass = SDL_BeginGPUCopyPass(cmd);
        uploads_copy(&gpu.patches, pass, gpu.mesh.vertices);
    }
    const VertexBuffer *overlay = &gpu.overlay.mesh;
    if (gpu.overlay.waiting) {
        if (!pass) pass = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = overlay->upload },
            &(SDL_GPUBufferRegion){ .buffer = overlay->vertices, .size = overlay->count * (Uint32)sizeof(OverlayVertex) },
            true);
    }
    instances_copy(&gpu.instances, cmd, &pass);
    if (pass) SDL_EndGPUCopyPass(pass);
}

// Record everything from the uploads to the images that post reads, or to color without post.
static void record_scene(SDL_GPUCommandBuffer *cmd, bool depth) {
    Target t = gpu.target;
    copy_waiting(cmd);
    if (gpu.shadow) draw_shadow(cmd);
    PassInputs inputs = pass_inputs();
    passes_run(&gpu.passes, cmd, false, &inputs);
    // The second output exists only with post and clears to zero.
    SDL_GPUColorTargetInfo outputs[2] = { { .clear_color = { t.r, t.g, t.b, 1 } } };
    for (Uint32 i = 0; i <= t.post; ++i) {
        SDL_GPUTexture *single = t.post ? gpu.scene[i].texture : gpu.color;
        outputs[i].texture = gpu.msaa[i] ? gpu.msaa[i] : single;
        outputs[i].resolve_texture = gpu.msaa[i] ? single : NULL;
        outputs[i].load_op = SDL_GPU_LOADOP_CLEAR;
        // Resolve inside the pass and drop the samples. A tile GPU never writes them to memory.
        outputs[i].store_op = gpu.msaa[i] ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo z = {
        .texture = gpu.depth, .clear_depth = 1,
        .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = gpu.depth_read && !gpu.distance.depth ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, outputs, t.post + 1, &z);
    draw_main(cmd, pass, depth);
    SDL_EndGPURenderPass(pass);
    bool half = half_visible();
    if (gpu.distance.depth && (half || passes_read(&gpu.passes, SCENE_DEPTH)))
        distance_draw(&gpu.distance, cmd, gpu.scene[1].texture);
    if (half) draw_half(cmd, depth);
    passes_run(&gpu.passes, cmd, true, &inputs);
    if (gpu.prefilter) draw_prefilter(cmd);
    if (gpu.upscaled[1]) draw_upscale(cmd);
}

static void draw_overlay(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipeline,
                         Uint32 vertices) {
    if (!vertices) return;
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ .buffer = gpu.overlay.mesh.vertices }, 1);
    SDL_BindGPUFragmentSamplers(pass, 0, &gpu.overlay.atlas, 1);
    float size[4] = { (float)gpu.target.width, (float)gpu.target.height };
    SDL_PushGPUVertexUniformData(cmd, 0, size, sizeof(size));
    SDL_DrawGPUPrimitives(pass, vertices, 1, 0, 0);
}

// Record post, or polish after it, and overlay in one pass, into the window's image or into color.
static void record_finish(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *window, const Ending *ending) {
    SDL_GPURenderPass *pass = NULL;
    SDL_GPUTexture *output = window ? window : gpu.color;
    Uint32 overlay = ending->overlay;
    if (gpu.target.post) {
        SDL_GPUTextureSamplerBinding images[3] = { gpu.scene[0], gpu.scene[1], gpu.scene[2] };
        if (gpu.upscaled[1]) images[0].texture = gpu.upscaled[1];
        bool polish = gpu.target.polish;
        pass = begin_post(cmd, gpu.post[POST][ending->shader[POST]][window && !polish], polish ? gpu.posted.texture : output,
                          images, 2 + gpu.target.prefilter, ending->params, params_bytes());
        if (polish) {
            SDL_EndGPURenderPass(pass);
            SDL_GPUTextureSamplerBinding read[2] = { gpu.posted, gpu.scene[1] };
            SDL_PushGPUFragmentUniformData(cmd, 1, ending->own, sizeof(ending->own));
            pass = begin_post(cmd, gpu.post[POLISH][ending->shader[POLISH]][window != NULL], output, read, 2,
                              ending->params, params_bytes());
        }
    } else if (overlay) {
        pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
            .texture = gpu.color, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE,
        }, 1, NULL);
    }
    if (!pass) return;
    draw_overlay(cmd, pass, window ? gpu.overlay.window_pipeline : gpu.overlay.pipeline, overlay);
    SDL_EndGPURenderPass(pass);
}

// Record one frame into color.
static void record_frame(SDL_GPUCommandBuffer *cmd, bool depth) {
    record_scene(cmd, depth);
    record_finish(cmd, NULL, &gpu.ending);
}

// The GPU has the frame. Its uploads are done and its results can be kept.
static void frame_submitted(bool only_in_window) {
    instances_submitted(&gpu.instances);
    passes_submitted(&gpu.passes);
    uploads_clear(&gpu.patches);
    gpu.overlay.waiting = false;
    gpu.only_in_window = only_in_window;
    gpu.shown = gpu.ending;
    gpu.drawn_faces = (1u << SHADOW_FACES) - 1;
    gpu.drawn = true;
}

// Take over what waits, so that it cannot pile up while nobody looks, and draw nothing.
static bool skip_frame(SDL_GPUCommandBuffer *cmd) {
    copy_waiting(cmd);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) return error("submit");
    instances_submitted(&gpu.instances);
    uploads_clear(&gpu.patches);
    gpu.overlay.waiting = false;
    return true;
}

// Draw one frame. With a fence, neither show nor capture it.
static bool draw_frame(bool depth, Uint8 *rgb, size_t len, SDL_GPUFence **fence) {
    Target t = gpu.target;
    bool capture = len != 0;
    if (!drawable()) return false;
    if (capture ? !rgb || len != t.width * t.height * 3 : !gpu.window && !fence)
        return SDL_SetError("invalid RGB buffer size for the %ux%u target", t.width, t.height);
    if (capture && !ensure_download()) return error("download buffer");
    if (!prepare_frame(depth)) return false;
    bool direct = t.fewer_copies && t.post && !capture && !fence;
    if (direct && !prepare_window()) return false;
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("command buffer");
    SDL_GPUTexture *swap = NULL;
    Uint32 w, h;
    if (!fence && !acquire_swapchain(cmd, &swap, &w, &h)) return false;
    // A minimized window can still render a fresh frame for capture.
    if (gpu.window && !swap && !capture && !fence) {
        if (gpu.keep_pace) return skip_frame(cmd);
        SDL_Delay(16);
        return SDL_SubmitGPUCommandBuffer(cmd);
    }
    // A window of another size still needs the scaled copy.
    direct = direct && swap && w == t.width && h == t.height;
    record_scene(cmd, depth);
    record_finish(cmd, direct ? swap : NULL, &gpu.ending);
    if (swap && !direct) present(cmd, gpu.color, t.width, t.height, swap, w, h);
    if (capture) {
        if (!readback(cmd, gpu.color, gpu.download, t.width, t.height, rgb)) return false;
    } else if (fence) {
        if (!(*fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd))) return error("submit");
    } else if (!SDL_SubmitGPUCommandBuffer(cmd)) return error("present");
    frame_submitted(direct);
    release_picture(); // This scene has its own picture now.
    return true;
}

bool gpu_frame(bool depth, Uint8 *rgb, size_t len) { return draw_frame(depth, rgb, len, NULL); }

bool gpu_frame_hidden(bool depth) {
    // Wait for the oldest one, so that at most HIDDEN_FRAMES are in flight, as with a display.
    if (!settle(&gpu.hidden[gpu.next_hidden])) return error("wait");
    if (!draw_frame(depth, NULL, 0, &gpu.hidden[gpu.next_hidden])) return false;
    gpu.next_hidden = (gpu.next_hidden + 1) % HIDDEN_FRAMES;
    return true;
}

bool gpu_finish(void) {
    if (!gpu.device) return SDL_SetError("finish requires an open session");
    for (int i = 0; i < HIDDEN_FRAMES; ++i)
        if (!settle(&gpu.hidden[i])) return error("wait");
    return SDL_WaitForGPUIdle(gpu.device) || error("wait");
}

// Fill the GPU with equal frames and time them together. SDL has no GPU timestamps, so this
// divides out the one fence wait and the start of the first frame.
Uint64 gpu_time_frames(bool depth, Uint32 frames) {
    if (!drawable()) return 0;
    if (!frames || frames > MAX_TIMED_FRAMES) {
        SDL_SetError("time_frames needs 1 to %d frames", MAX_TIMED_FRAMES);
        return 0;
    }
    if (!prepare_frame(depth)) return 0;
    SDL_WaitForGPUIdle(gpu.device);
    SDL_GPUFence *fence = NULL;
    Uint64 start = SDL_GetTicksNS();
    for (Uint32 i = 0; i < frames; ++i) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        if (!cmd) return error("command buffer"), 0;
        record_frame(cmd, depth);
        if (i + 1 == frames ? !(fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd)) : !SDL_SubmitGPUCommandBuffer(cmd))
            return error("submit"), 0;
        frame_submitted(false);
    }
    bool done = SDL_WaitForGPUFences(gpu.device, true, &fence, 1);
    Uint64 elapsed = SDL_GetTicksNS() - start;
    SDL_ReleaseGPUFence(gpu.device, fence);
    if (!done) return error("wait"), 0;
    release_picture();
    return SDL_max(elapsed, 1);
}

// SDL frees released memory only after the GPU finishes with it. With a window, Vulkan
// returns emptied blocks to the driver only on a submission that presents, so present the
// loading picture, which is already on screen. Do all of it before anything allocates.
static void reclaim(void) {
    SDL_WaitForGPUIdle(gpu.device);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    SDL_GPUTexture *swap;
    Uint32 w, h;
    if (cmd && acquire_swapchain(cmd, &swap, &w, &h)) {
        if (swap && gpu.picture)
            present(cmd, gpu.picture, gpu.picture_size.width, gpu.picture_size.height, swap, w, h);
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    SDL_WaitForGPUIdle(gpu.device);
}

// Give up on a scene that failed to open. After unload, the window stays for a retry.
static void discard(void) {
    // Closing and reclaiming can replace the message that the caller should read.
    char reason[1024];
    SDL_strlcpy(reason, SDL_GetError(), sizeof(reason));
    if (gpu.kept) {
        release_scene();
        reclaim();
    } else {
        gpu_close();
    }
    SDL_SetError("%s", reason);
}

// Make a loading picture of the background color, for a scene that never drew a frame.
static bool blank_picture(void) {
    gpu.picture_size = (ImageSize){ gpu.target.width, gpu.target.height };
    gpu.picture = SDL_CreateGPUTexture(gpu.device, &(SDL_GPUTextureCreateInfo){
        .width = gpu.target.width, .height = gpu.target.height, .layer_count_or_depth = 1, .num_levels = 1,
        .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    });
    SDL_GPUCommandBuffer *cmd = gpu.picture ? SDL_AcquireGPUCommandBuffer(gpu.device) : NULL;
    if (cmd) {
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
            .texture = gpu.picture, .clear_color = { gpu.target.r, gpu.target.g, gpu.target.b, 1 },
            .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
        }, 1, NULL);
        SDL_EndGPURenderPass(pass);
        if (SDL_SubmitGPUCommandBuffer(cmd)) return true;
    }
    release_picture();
    return false;
}

// Finish the last frame once more into color. Its images and overlay vertices are still there.
static bool fetch_window_frame(void) {
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return false;
    record_finish(cmd, NULL, &gpu.shown);
    return SDL_SubmitGPUCommandBuffer(cmd);
}

bool gpu_unload(void) {
    if (!gpu.device) return SDL_SetError("unload requires an open session");
    if (!gpu.loaded) return true;
    if (gpu.only_in_window && !(ensure_post(&gpu.shown, false, COLOR) && fetch_window_frame())) return error("loading picture");
    if (gpu.drawn) {
        release_picture();
        gpu.picture = gpu.color;
        gpu.picture_size = (ImageSize){ gpu.target.width, gpu.target.height };
        gpu.color = NULL;
    } else if (!gpu.picture && !blank_picture()) return error("loading picture");
    gpu.kept = true;
    release_scene();
    reclaim();
    return true;
}

bool gpu_loading_paint(const Rect *area, const ImageSize *size, const Uint8 *rgba, size_t len) {
    if (!gpu.picture) return SDL_SetError("loading_paint requires unload or surface_layers and no frame since");
    Uint32 width = gpu.picture_size.width, height = gpu.picture_size.height;
    if (!area || !area->width || !area->height || area->x >= width || area->width > width - area->x ||
        area->y >= height || area->height > height - area->y)
        return SDL_SetError("loading area must be nonempty and within the %ux%u picture", width, height);
    if (!size || !size->width || !size->height || size->width > 4096 || size->height > 4096 ||
        !rgba || len != size->width * size->height * 4)
        return SDL_SetError("invalid loading image dimensions or RGBA byte count");

    SDL_GPUTextureCreateInfo info = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = COLOR, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = size->width, .height = size->height, .layer_count_or_depth = 1, .num_levels = 1,
    };
    SDL_GPUTextureSamplerBinding image = { 0 };
    SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = (Uint32)len,
    });
    bool done = false;
    if (staging && upload_texture(&image, &info, staging, rgba)) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        if (cmd) {
            SDL_BlitGPUTexture(cmd, &(SDL_GPUBlitInfo){
                .source = { .texture = image.texture, .w = size->width, .h = size->height },
                .destination = {
                    .texture = gpu.picture, .x = area->x, .y = area->y, .w = area->width, .h = area->height,
                },
                .load_op = SDL_GPU_LOADOP_LOAD, .filter = SDL_GPU_FILTER_LINEAR,
            });
            done = SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    if (!done) error("loading paint");
    if (image.texture) SDL_ReleaseGPUTexture(gpu.device, image.texture);
    if (staging) SDL_ReleaseGPUTransferBuffer(gpu.device, staging);
    return done;
}

bool gpu_loading_frame(Uint8 *rgb, size_t len) {
    if (!gpu.picture) return SDL_SetError("loading_frame requires unload or surface_layers and no frame since");
    Uint32 width = gpu.picture_size.width, height = gpu.picture_size.height;
    bool capture = len != 0;
    if (capture ? !rgb || len != (size_t)width * height * 3 : !gpu.window)
        return SDL_SetError("invalid RGB buffer size for the %ux%u loading picture", width, height);
    if (capture && !gpu.picture_download &&
        !(gpu.picture_download = SDL_CreateGPUTransferBuffer(gpu.device, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = width * height * 4,
        }))) return error("download buffer");
    // Answer the desktop without taking events from the next poll.
    if (gpu.window) SDL_PumpEvents();
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
    if (!cmd) return error("command buffer");
    SDL_GPUTexture *swap;
    Uint32 w, h;
    if (!acquire_swapchain(cmd, &swap, &w, &h)) return false;
    if (swap) present(cmd, gpu.picture, width, height, swap, w, h);
    else if (gpu.window && !capture) SDL_Delay(16);
    if (capture) return readback(cmd, gpu.picture, gpu.picture_download, width, height, rgb);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) return error("present");
    return true;
}
