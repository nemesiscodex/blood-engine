#include "code.h"
#include "passes.h"

SDL_COMPILE_TIME_ASSERT(pass_size, sizeof(Pass) == 40);

static const char *const scene_names[] = { "SCENE_COLOR", "SCENE_SECOND", "SCENE_DEPTH", "SHADOW_ATLAS" };

// Compare the shader with the description, because a mismatch would reach the driver unchecked.
static bool matches(const Uint32 *words, size_t count, const char *name, const Pass *pass, Uint32 inputs, Uint32 outputs) {
    enum { DECORATE = 71, EXECUTION_MODE = 16, LOCAL_SIZE = 17, BINDING = 33, DESCRIPTOR_SET = 34 };
    Uint32 bound = words[3];
    // SPIR-V allows no more ids. An optimized shader leaves gaps, so its bound can exceed its length.
    if (bound > 0x3fffff) return SDL_SetError("invalid shader: %s.comp", name);
    // Set and binding of every id, plus one.
    Uint32 (*places)[2] = SDL_calloc(bound, sizeof(*places));
    if (!places) return false;
    bool good = true;
    for (size_t at = 5; good && at < count;) {
        const Uint32 *op = words + at;
        Uint32 length = op[0] >> 16, code = op[0] & 0xffff;
        if (!length || length > count - at) {
            good = SDL_SetError("invalid shader: %s.comp", name);
        } else if (code == EXECUTION_MODE && length == 6 && op[2] == LOCAL_SIZE) {
            const Uint32 *size = pass->group_size;
            if (op[3] != size[0] || op[4] != size[1] || op[5] != size[2])
                good = SDL_SetError("%s.comp has local size %ux%ux%u, but the pass says %ux%ux%u", name, op[3], op[4], op[5],
                                    size[0], size[1], size[2]);
        } else if (code == DECORATE && length == 4 && op[1] < bound) {
            if (op[2] == DESCRIPTOR_SET) places[op[1]][0] = op[3] + 1;
            if (op[2] == BINDING) places[op[1]][1] = op[3] + 1;
        }
        at += length;
    }
    const Uint32 most[3] = { inputs + pass->tables, outputs, 2 };
    for (Uint32 i = 0; good && i < bound; ++i) {
        Uint32 set = places[i][0], binding = places[i][1];
        if (set && binding && (set > 3 || binding > most[set - 1]))
            good = SDL_SetError("%s.comp uses set %u binding %u, but the pass has %u inputs, %u tables and %u outputs", name,
                                set - 1, binding - 1, inputs, pass->tables, outputs);
    }
    SDL_free(places);
    return good;
}

static SDL_GPUComputePipeline *create_pipeline(SDL_GPUDevice *device, const char *name, const Pass *pass,
                                               Uint32 inputs, Uint32 outputs) {
    size_t size;
    Uint8 *code = shader_code(device, name, ".comp", &size);
    if (!code) return NULL;
    bool metal = uses_metal(device);
    SDL_GPUComputePipeline *pipeline = NULL;
    if (metal || matches((const Uint32 *)(void *)code, size / 4, name, pass, inputs, outputs))
        pipeline = SDL_CreateGPUComputePipeline(device, &(SDL_GPUComputePipelineCreateInfo){
            .code = code, .code_size = size, .entrypoint = metal ? "main0" : "main",
            .format = metal ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV,
            .num_samplers = inputs, .num_readonly_storage_buffers = pass->tables,
            .num_readwrite_storage_textures = outputs, .num_uniform_buffers = 2,
            .threadcount_x = pass->group_size[0], .threadcount_y = pass->group_size[1],
            .threadcount_z = pass->group_size[2],
        });
    SDL_free(code);
    return pipeline;
}

static SDL_GPUSampler *clamped(SDL_GPUDevice *device, SDL_GPUFilter filter) {
    return SDL_CreateGPUSampler(device, &(SDL_GPUSamplerCreateInfo){
        .min_filter = filter, .mag_filter = filter,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    });
}

static bool valid(const Passes *s, const char *name, const Pass *pass, const PassInputs *available,
                  const Uint32 *inputs, size_t input_count, const Output *outputs, size_t output_count) {
    if (s->count == MAX_PASSES) return SDL_SetError("pass %s is beyond the limit of %d passes", name, MAX_PASSES);
    for (int i = 0; i < 3; ++i) {
        if (!pass->groups[i] || pass->groups[i] > MAX_GROUPS)
            return SDL_SetError("pass %s has %ux%ux%u groups, but each must be 1 to %d", name, pass->groups[0],
                                pass->groups[1], pass->groups[2], MAX_GROUPS);
        if (!pass->group_size[i] || pass->group_size[i] > MAX_GROUP_THREADS)
            return SDL_SetError("pass %s: each side of group_size must be 1 to %d", name, MAX_GROUP_THREADS);
    }
    if ((Uint64)pass->group_size[0] * pass->group_size[1] * pass->group_size[2] > MAX_GROUP_THREADS)
        return SDL_SetError("pass %s has more than %d threads per group", name, MAX_GROUP_THREADS);
    if (pass->after > 1 || pass->every_frame > 1)
        return SDL_SetError("pass %s: after and every_frame must be 0 or 1", name);
    if (pass->vec4s > MAX_PASS_VEC4S)
        return SDL_SetError("pass %s has %u uniform vec4s, but at most %d fit", name, pass->vec4s, MAX_PASS_VEC4S);
    if (pass->tables > available->tables->count)
        return SDL_SetError("pass %s reads %u tables, but the session has %u", name, pass->tables, available->tables->count);
    if (input_count > MAX_PASS_INPUTS || (input_count && !inputs))
        return SDL_SetError("pass %s has %zu inputs, but at most %d fit", name, input_count, MAX_PASS_INPUTS);
    if (!output_count || output_count > MAX_PASS_OUTPUTS || !outputs)
        return SDL_SetError("pass %s has %zu outputs, but must have 1 to %d", name, output_count, MAX_PASS_OUTPUTS);
    const Textures *textures = available->textures;
    for (size_t i = 0; i < output_count; ++i) {
        Output o = outputs[i];
        if (o.texture >= textures->count || !textures->items[o.texture].written)
            return SDL_SetError("pass %s output %zu is texture %u, which is not a written one", name, i, o.texture);
        if (o.level >= textures->items[o.texture].levels)
            return SDL_SetError("pass %s output %zu is level %u of %u", name, i, o.level, textures->items[o.texture].levels);
        for (size_t k = 0; k < i; ++k)
            if (outputs[k].texture == o.texture && outputs[k].level == o.level)
                return SDL_SetError("pass %s writes texture %u level %u twice", name, o.texture, o.level);
    }
    for (size_t i = 0; i < input_count; ++i) {
        Uint32 input = inputs[i];
        if (input >= SCENE_COLOR && input < SCENE_INPUTS) {
            const char *what = scene_names[input - SCENE_COLOR];
            if (!available->scene[input - SCENE_COLOR])
                return SDL_SetError("pass %s input %zu is %s, which this session does not have", name, i, what);
            if (!pass->after && input != SHADOW_ATLAS)
                return SDL_SetError("pass %s input %zu is %s, which only passes after the main one can read", name, i, what);
            continue;
        }
        if (input >= textures->count)
            return SDL_SetError("pass %s input %zu is texture %u, but the session has %u", name, i, input, textures->count);
        for (size_t k = 0; k < output_count; ++k)
            if (outputs[k].texture == input)
                return SDL_SetError("pass %s reads and writes texture %u. Use two textures", name, input);
    }
    return true;
}

bool passes_add(Passes *s, SDL_GPUDevice *device, const char *name, const Pass *pass, const PassInputs *available,
                const Uint32 *inputs, size_t input_count, const Output *outputs, size_t output_count) {
    if (!valid(s, name, pass, available, inputs, input_count, outputs, output_count)) return false;
    if (!s->linear && !(s->linear = clamped(device, SDL_GPU_FILTER_LINEAR))) return false;
    if (!s->nearest && !(s->nearest = clamped(device, SDL_GPU_FILTER_NEAREST))) return false;
    SDL_GPUComputePipeline *pipeline = create_pipeline(device, name, pass, (Uint32)input_count, (Uint32)output_count);
    if (!pipeline) return false;
    ComputePass *added = &s->items[s->count++];
    *added = (ComputePass){
        .info = *pass, .pipeline = pipeline, .wanted = pass->every_frame,
        .input_count = (Uint32)input_count, .output_count = (Uint32)output_count,
    };
    if (input_count) SDL_memcpy(added->inputs, inputs, input_count * sizeof(*inputs));
    for (size_t i = 0; i < output_count; ++i)
        added->outputs[i] = (SDL_GPUStorageTextureReadWriteBinding){
            .texture = available->textures->bindings[outputs[i].texture].texture, .mip_level = outputs[i].level,
        };
    return true;
}

void passes_close(Passes *s, SDL_GPUDevice *device) {
    for (Uint32 i = 0; i < s->count; ++i) SDL_ReleaseGPUComputePipeline(device, s->items[i].pipeline);
    if (s->linear) SDL_ReleaseGPUSampler(device, s->linear);
    if (s->nearest) SDL_ReleaseGPUSampler(device, s->nearest);
    SDL_zerop(s);
}

static bool exists(const Passes *s, Uint32 pass) {
    return pass < s->count || SDL_SetError("pass %u does not exist: the session has %u", pass, s->count);
}

bool passes_params(Passes *s, Uint32 pass, const float *values, size_t count) {
    if (!exists(s, pass)) return false;
    Uint32 expected = s->items[pass].info.vec4s * 4;
    if (!values || !count || count != expected)
        return SDL_SetError("pass %u takes %u uniform floats, not %zu", pass, expected, count);
    SDL_memcpy(s->items[pass].values, values, count * sizeof(float));
    return true;
}

bool passes_want(Passes *s, Uint32 pass) {
    if (!exists(s, pass)) return false;
    s->items[pass].wanted = true;
    return true;
}

bool passes_read(const Passes *s, Uint32 input) {
    for (Uint32 i = 0; i < s->count; ++i)
        for (Uint32 k = 0; s->items[i].wanted && k < s->items[i].input_count; ++k)
            if (s->items[i].inputs[k] == input) return true;
    return false;
}

void passes_run(const Passes *s, SDL_GPUCommandBuffer *cmd, bool after, const PassInputs *in) {
    for (Uint32 i = 0; i < s->count; ++i) {
        const ComputePass *p = &s->items[i];
        if (!p->wanted || p->info.after != after) continue;
        // One SDL pass each, because SDL orders reads after writes only between passes.
        SDL_GPUComputePass *pass = SDL_BeginGPUComputePass(cmd, p->outputs, p->output_count, NULL, 0);
        SDL_BindGPUComputePipeline(pass, p->pipeline);
        SDL_GPUTextureSamplerBinding inputs[MAX_PASS_INPUTS];
        for (Uint32 k = 0; k < p->input_count; ++k) {
            Uint32 input = p->inputs[k];
            if (input < SCENE_COLOR) inputs[k] = in->textures->bindings[input];
            else inputs[k] = (SDL_GPUTextureSamplerBinding){
                .texture = in->scene[input - SCENE_COLOR],
                .sampler = input < SCENE_DEPTH ? s->linear : s->nearest,
            };
        }
        if (p->input_count) SDL_BindGPUComputeSamplers(pass, 0, inputs, p->input_count);
        if (p->info.tables) SDL_BindGPUComputeStorageBuffers(pass, 0, in->tables->buffers, p->info.tables);
        SDL_PushGPUComputeUniformData(cmd, 0, in->params, in->params_bytes);
        // Every shader has the second block, so that the Metal buffer numbers never move.
        SDL_PushGPUComputeUniformData(cmd, 1, p->values, SDL_max(1u, p->info.vec4s) * 4 * sizeof(float));
        SDL_DispatchGPUCompute(pass, p->info.groups[0], p->info.groups[1], p->info.groups[2]);
        SDL_EndGPUComputePass(pass);
    }
}

void passes_submitted(Passes *s) {
    for (Uint32 i = 0; i < s->count; ++i) s->items[i].wanted = s->items[i].info.every_frame;
}
