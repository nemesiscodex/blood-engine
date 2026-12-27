#include "code.h"
#include "half.h"

// A fullscreen triangle with one fragment shader. Without an output it writes only depth.
static SDL_GPUGraphicsPipeline *pipeline(SDL_GPUDevice *device, SDL_GPUShader *vs, const char *name, Uint32 uniforms,
                                         Uint32 samplers, const SDL_GPUColorTargetDescription *output) {
    SDL_GPUShader *fs = load_shader(device, name, ".frag", "main0", SDL_GPU_SHADERSTAGE_FRAGMENT, uniforms, samplers, 0, NULL);
    if (!fs) return NULL;
    SDL_GPUGraphicsPipeline *result = SDL_CreateGPUGraphicsPipeline(device, &(SDL_GPUGraphicsPipelineCreateInfo){
        .vertex_shader = vs, .fragment_shader = fs,
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .enable_depth_clip = true },
        .depth_stencil_state = {
            .enable_depth_test = !output, .enable_depth_write = !output, .compare_op = SDL_GPU_COMPAREOP_ALWAYS,
        },
        .target_info = {
            .color_target_descriptions = output, .num_color_targets = output ? 1 : 0,
            .depth_stencil_format = output ? SDL_GPU_TEXTUREFORMAT_INVALID : HALF_DEPTH,
            .has_depth_stencil_target = !output,
        },
    });
    SDL_ReleaseGPUShader(device, fs);
    return result;
}

static SDL_GPUSampler *nearest(SDL_GPUDevice *device) {
    return SDL_CreateGPUSampler(device, &(SDL_GPUSamplerCreateInfo){
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    });
}

static SDL_GPUShader *fullscreen(SDL_GPUDevice *device) {
    return load_shader(device, "half", ".vert", "main0", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0, NULL);
}

bool distance_open(SceneDistance *s, SDL_GPUDevice *device, Uint32 width, Uint32 height) {
    s->depth = SDL_CreateGPUTexture(device, &(SDL_GPUTextureCreateInfo){
        .width = width, .height = height, .layer_count_or_depth = 1, .num_levels = 1, .format = HALF_DEPTH,
        .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    });
    s->nearest = s->depth ? nearest(device) : NULL;
    SDL_GPUShader *vs = s->nearest ? fullscreen(device) : NULL;
    if (vs) {
        s->pipeline = pipeline(device, vs, "distance_depth", 1, 1, NULL);
        SDL_ReleaseGPUShader(device, vs);
    }
    if (s->pipeline) return true;
    distance_close(s, device);
    return false;
}

void distance_close(SceneDistance *s, SDL_GPUDevice *device) {
    if (s->depth) SDL_ReleaseGPUTexture(device, s->depth);
    if (s->nearest) SDL_ReleaseGPUSampler(device, s->nearest);
    if (s->pipeline) SDL_ReleaseGPUGraphicsPipeline(device, s->pipeline);
    *s = (SceneDistance){ .source = s->source };
}

void distance_draw(const SceneDistance *s, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *second) {
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &(SDL_GPUDepthStencilTargetInfo){
        .texture = s->depth, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE,
    });
    SDL_BindGPUGraphicsPipeline(pass, s->pipeline);
    SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ second, s->nearest }, 1);
    float settings[8] = { (float)s->source.channel, (float)s->source.linear, 0, 0, s->source.near_plane, s->source.far_plane };
    SDL_PushGPUFragmentUniformData(cmd, 0, settings, sizeof(settings));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

bool half_open(HalfLayer *s, SDL_GPUDevice *device, Uint32 width, Uint32 height, SDL_GPUTextureFormat scene, float edge) {
    SDL_zerop(s);
    s->edge = edge;
    SDL_GPUTextureCreateInfo texture = {
        .width = (width + 1) / 2, .height = (height + 1) / 2, .layer_count_or_depth = 1, .num_levels = 1,
        .format = HALF_COLOR, .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
    };
    if (!(s->color = SDL_CreateGPUTexture(device, &texture))) goto fail;
    texture.format = HALF_DEPTH;
    texture.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (!(s->depth = SDL_CreateGPUTexture(device, &texture))) goto fail;
    if (!(s->nearest = nearest(device))) goto fail;
    SDL_GPUShader *vs = fullscreen(device);
    if (!vs) goto fail;
    s->reduce = pipeline(device, vs, "half_depth", 1, 1, NULL);
    if (s->reduce) s->over = pipeline(device, vs, "half_over", 1, 3, &(SDL_GPUColorTargetDescription){
        .format = scene,
        // The layer is premultiplied. Keep the scene's alpha, as blended spans at full size do.
        .blend_state = {
            .enable_blend = true,
            .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
            .color_blend_op = SDL_GPU_BLENDOP_ADD,
            .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO,
            .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
            .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
        },
    });
    SDL_ReleaseGPUShader(device, vs);
    if (s->over) return true;
fail:
    half_close(s, device);
    return false;
}

void half_close(HalfLayer *s, SDL_GPUDevice *device) {
    if (s->color) SDL_ReleaseGPUTexture(device, s->color);
    if (s->depth) SDL_ReleaseGPUTexture(device, s->depth);
    if (s->nearest) SDL_ReleaseGPUSampler(device, s->nearest);
    if (s->reduce) SDL_ReleaseGPUGraphicsPipeline(device, s->reduce);
    if (s->over) SDL_ReleaseGPUGraphicsPipeline(device, s->over);
    SDL_zerop(s);
}

SDL_GPURenderPass *half_begin(const HalfLayer *s, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene_depth,
                              const DepthSource *source) {
    SDL_GPUDepthStencilTargetInfo depth = {
        .texture = s->depth, .load_op = SDL_GPU_LOADOP_DONT_CARE, .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, NULL, 0, &depth);
    SDL_BindGPUGraphicsPipeline(pass, s->reduce);
    SDL_BindGPUFragmentSamplers(pass, 0, &(SDL_GPUTextureSamplerBinding){ scene_depth, s->nearest }, 1);
    float settings[4] = { source ? 1 : 0, s->edge };
    SDL_PushGPUFragmentUniformData(cmd, 0, settings, sizeof(settings));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    depth.load_op = SDL_GPU_LOADOP_LOAD;
    return SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
        .texture = s->color, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
    }, 1, &depth);
}

void half_over(const HalfLayer *s, SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *scene, SDL_GPUTexture *scene_depth,
               const DepthSource *source) {
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &(SDL_GPUColorTargetInfo){
        .texture = scene, .load_op = SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE,
    }, 1, NULL);
    SDL_BindGPUGraphicsPipeline(pass, s->over);
    SDL_BindGPUFragmentSamplers(pass, 0, (SDL_GPUTextureSamplerBinding[]){
        { s->color, s->nearest }, { s->depth, s->nearest }, { scene_depth, s->nearest },
    }, 3);
    float settings[4] = { s->edge };
    if (source) {
        settings[1] = (float)source->linear;
        settings[2] = source->near_plane;
        settings[3] = source->far_plane;
    }
    SDL_PushGPUFragmentUniformData(cmd, 0, settings, sizeof(settings));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}
