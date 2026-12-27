#include "instances.h"

SDL_COMPILE_TIME_ASSERT(mesh_size, sizeof(Mesh) == 32);
SDL_COMPILE_TIME_ASSERT(skin_size, sizeof(Skin) == 12);
SDL_COMPILE_TIME_ASSERT(instance_size, sizeof(Instance) == 72);

static bool valid_geometry(const Geometry *g) {
    size_t vertices = g->floats / SURFACE_FLOATS;
    if (!g->meshes || !g->mesh_count || g->mesh_count > MAX_RECORDS)
        return SDL_SetError("meshes needs 1 to %d meshes", MAX_RECORDS);
    if (!g->vertices || !vertices || g->floats % SURFACE_FLOATS || g->floats > UINT32_MAX / sizeof(float))
        return SDL_SetError("mesh vertices need %d floats each and at most 2^32 - 1 bytes", SURFACE_FLOATS);
    if (!g->indices || !g->index_count || g->index_count > UINT32_MAX / sizeof(Uint32))
        return SDL_SetError("mesh indices must be nonempty and at most 2^32 - 1 bytes");
    if (g->skin_count > vertices || (g->skin_count && !g->skins))
        return SDL_SetError("%zu skins exceed %zu mesh vertices", g->skin_count, vertices);
    if (!g->instances || g->instances > MAX_RECORDS || g->joints > MAX_RECORDS)
        return SDL_SetError("reserve 1 to %d instances and at most as many joints", MAX_RECORDS);
    for (size_t i = 0; i < g->mesh_count; ++i) {
        Mesh m = g->meshes[i];
        if (!m.index_count || m.index_count % 3 || m.first_index > g->index_count ||
            m.index_count > g->index_count - m.first_index)
            return SDL_SetError("mesh %zu has an invalid index range", i);
        if (!m.vertex_count || m.first_vertex > vertices || m.vertex_count > vertices - m.first_vertex)
            return SDL_SetError("mesh %zu has an invalid vertex range", i);
        if (m.cull_back > 1 || m.premultiplied >= BLENDS)
            return SDL_SetError("mesh %zu: cull_back must be 0 or 1 and premultiplied 0 to 2", i);
        if (m.shader >= FRAGMENTS)
            return SDL_SetError("mesh %zu has shader %u, but the last is %d", i, m.shader, FRAGMENTS - 1);
        if (m.joints > MAX_JOINTS || m.joints > g->joints)
            return SDL_SetError("mesh %zu has %u joints, above %d or the %u reserved",
                                i, m.joints, MAX_JOINTS, g->joints);
        const Uint32 *indices = g->indices + m.first_index;
        for (Uint32 k = 0; k < m.index_count; ++k)
            if (indices[k] >= m.vertex_count)
                return SDL_SetError("mesh %zu index %u is %u, but the mesh has %u vertices",
                                    i, k, indices[k], m.vertex_count);
        if (!m.joints) continue;
        if (m.first_vertex + m.vertex_count > g->skin_count)
            return SDL_SetError("mesh %zu needs skins for vertices up to %u, but only %zu were passed",
                                i, m.first_vertex + m.vertex_count, g->skin_count);
        for (Uint32 v = 0; v < m.vertex_count; ++v) {
            Skin skin = g->skins[m.first_vertex + v];
            Uint32 sum = 0;
            for (int k = 0; k < 4; ++k) {
                if (skin.joints[k] >= m.joints)
                    return SDL_SetError("mesh %zu vertex %u uses joint %u of %u", i, v, skin.joints[k], m.joints);
                sum += skin.weights[k];
            }
            if (sum != UINT16_MAX)
                return SDL_SetError("mesh %zu vertex %u has weights that sum to %u, not 65535", i, v, sum);
        }
    }
    return true;
}

// Create a buffer that never changes and release its staging storage.
static SDL_GPUBuffer *fixed_buffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, const void *data, Uint32 bytes) {
    SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(device, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = bytes });
    SDL_GPUTransferBuffer *staging = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
    });
    bool done = false;
    void *p = buffer && staging ? SDL_MapGPUTransferBuffer(device, staging, false) : NULL;
    if (p) {
        SDL_memcpy(p, data, bytes);
        SDL_UnmapGPUTransferBuffer(device, staging);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        if (cmd) {
            SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
            SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = staging },
                &(SDL_GPUBufferRegion){ .buffer = buffer, .size = bytes }, false);
            SDL_EndGPUCopyPass(pass);
            done = SDL_SubmitGPUCommandBuffer(cmd);
        }
    }
    if (staging) SDL_ReleaseGPUTransferBuffer(device, staging);
    if (done) return buffer;
    if (buffer) SDL_ReleaseGPUBuffer(device, buffer);
    return NULL;
}

static bool open_stream(Stream *stream, SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, Uint32 bytes) {
    stream->data = SDL_calloc(1, bytes);
    if (!stream->data) return false;
    stream->buffer = SDL_CreateGPUBuffer(device, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = bytes });
    if (!stream->buffer) return false;
    stream->staging = SDL_CreateGPUTransferBuffer(device, &(SDL_GPUTransferBufferCreateInfo){
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes,
    });
    return stream->staging != NULL;
}

static void close_stream(Stream *stream, SDL_GPUDevice *device) {
    if (stream->staging) SDL_ReleaseGPUTransferBuffer(device, stream->staging);
    if (stream->buffer) SDL_ReleaseGPUBuffer(device, stream->buffer);
    SDL_free(stream->data);
}

static void touch(Stream *stream, Uint32 from, Uint32 bytes) {
    if (!bytes) return;
    bool clean = stream->from == stream->to;
    stream->from = clean ? from : SDL_min(stream->from, from);
    stream->to = clean ? from + bytes : SDL_max(stream->to, from + bytes);
}

bool instances_open(Instances *s, SDL_GPUDevice *device, const Geometry *g, bool shadows) {
    SDL_zerop(s);
    if (!valid_geometry(g)) return false;
    s->mesh_count = (Uint32)g->mesh_count;
    s->capacity = g->instances;
    s->joint_capacity = g->joints;
    s->shadows = shadows;
    // Each selected instance enters one main list and up to six faces.
    Uint32 entries = g->instances * (shadows ? 1 + SHADOW_FACES : 1);
    s->meshes = SDL_malloc(g->mesh_count * sizeof(Mesh));
    s->visible = SDL_malloc(g->instances * sizeof(Uint32));
    s->seen = SDL_calloc(g->instances, sizeof(Uint32));
    s->batches = SDL_malloc(entries * sizeof(Batch));
    if (shadows) s->casters = SDL_malloc(g->instances * sizeof(InstanceCaster));
    if (!s->meshes || !s->visible || !s->seen || !s->batches || (shadows && !s->casters)) goto fail;
    SDL_memcpy(s->meshes, g->meshes, g->mesh_count * sizeof(Mesh));
    s->vertices = fixed_buffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, g->vertices, (Uint32)(g->floats * sizeof(float)));
    if (!s->vertices) goto fail;
    s->indices = fixed_buffer(device, SDL_GPU_BUFFERUSAGE_INDEX, g->indices, (Uint32)(g->index_count * sizeof(Uint32)));
    if (!s->indices) goto fail;
    if (g->skin_count) {
        s->skins = fixed_buffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, g->skins, (Uint32)(g->skin_count * sizeof(Skin)));
        if (!s->skins) goto fail;
    }
    if (!open_stream(&s->instances, device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, g->instances * sizeof(Instance)) ||
        !open_stream(&s->order, device, SDL_GPU_BUFFERUSAGE_VERTEX, entries * sizeof(Uint32))) goto fail;
    if (g->joints) {
        Uint32 bytes = g->joints * JOINT_FLOATS * sizeof(float);
        if (!open_stream(&s->joints, device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, bytes)) goto fail;
        // Start from identity so a joint that was never set draws its bind pose.
        float *rows = (float *)s->joints.data;
        for (Uint32 i = 0; i < g->joints; ++i, rows += JOINT_FLOATS) rows[0] = rows[5] = rows[10] = 1;
        s->joints.bytes = bytes;
        touch(&s->joints, 0, bytes);
    }
    return true;
fail:
    instances_close(s, device);
    return false;
}

void instances_close(Instances *s, SDL_GPUDevice *device) {
    if (s->vertices) SDL_ReleaseGPUBuffer(device, s->vertices);
    if (s->indices) SDL_ReleaseGPUBuffer(device, s->indices);
    if (s->skins) SDL_ReleaseGPUBuffer(device, s->skins);
    close_stream(&s->instances, device);
    close_stream(&s->joints, device);
    close_stream(&s->order, device);
    SDL_free(s->meshes);
    SDL_free(s->visible);
    SDL_free(s->casters);
    SDL_free(s->seen);
    SDL_free(s->batches);
    SDL_zerop(s);
}

static bool valid_instances(const Instances *s, const Instance *values, size_t count) {
    if (!s->meshes) return SDL_SetError("instances require a successful meshes call");
    if (count && !values) return SDL_SetError("missing instance values");
    for (size_t i = 0; i < count; ++i) {
        if (values[i].mesh >= s->mesh_count)
            return SDL_SetError("instance value %zu uses mesh %u of %u", i, values[i].mesh, s->mesh_count);
        Uint32 joints = s->meshes[values[i].mesh].joints, first = values[i].first_joint;
        if (joints ? first > s->joint_capacity || joints > s->joint_capacity - first : first != 0)
            return SDL_SetError("instance value %zu needs %u joints from %u, but %u are reserved",
                                i, joints, first, s->joint_capacity);
    }
    return true;
}

bool instances_replace(Instances *s, const Instance *values, size_t count) {
    if (!valid_instances(s, values, count)) return false;
    if (count > s->capacity) return SDL_SetError("%zu instances exceed the %u reserved", count, s->capacity);
    Uint32 bytes = (Uint32)(count * sizeof(Instance));
    if (count) SDL_memcpy(s->instances.data, values, bytes);
    s->instances.bytes = bytes;
    s->instances.from = s->instances.to = 0;
    touch(&s->instances, 0, bytes);
    s->count = s->visible_count = (Uint32)count;
    for (Uint32 i = 0; i < s->count; ++i) s->visible[i] = i;
    s->caster_count = 0;
    s->regroup = true;
    return true;
}

bool instances_patch(Instances *s, Uint32 first, const Instance *values, size_t count) {
    if (!valid_instances(s, values, count)) return false;
    if (!count || first > s->count || count > s->count - first)
        return SDL_SetError("instance patch of %zu from %u must be nonempty and within %u instances",
                            count, first, s->count);
    Instance *old = (Instance *)s->instances.data + first;
    for (size_t i = 0; i < count; ++i) s->regroup |= old[i].mesh != values[i].mesh;
    SDL_memcpy(old, values, count * sizeof(Instance));
    touch(&s->instances, first * (Uint32)sizeof(Instance), (Uint32)(count * sizeof(Instance)));
    return true;
}

bool instances_joints(Instances *s, Uint32 first, const float *matrices, size_t floats) {
    size_t count = floats / JOINT_FLOATS;
    if (!matrices || !count || floats % JOINT_FLOATS)
        return SDL_SetError("joints need one or more matrices of %d floats", JOINT_FLOATS);
    if (first > s->joint_capacity || count > s->joint_capacity - first)
        return SDL_SetError("%zu joints from %u exceed the %u reserved", count, first, s->joint_capacity);
    Uint32 stride = JOINT_FLOATS * sizeof(float);
    SDL_memcpy(s->joints.data + first * stride, matrices, count * stride);
    touch(&s->joints, first * stride, (Uint32)count * stride);
    return true;
}

// Start one selection. Each instance may then appear once.
static bool begin_selection(Instances *s, const void *items, size_t count) {
    if (!s->meshes) return SDL_SetError("a selection requires a successful meshes call");
    if ((count && !items) || count > s->count)
        return SDL_SetError("%zu selected instances exceed the %u uploaded", count, s->count);
    if (!++s->stamp) {
        SDL_memset(s->seen, 0, s->capacity * sizeof(Uint32));
        s->stamp = 1;
    }
    return true;
}

static bool select_one(Instances *s, Uint32 instance, size_t at) {
    if (instance >= s->count)
        return SDL_SetError("selection %zu is instance %u of %u", at, instance, s->count);
    if (s->seen[instance] == s->stamp)
        return SDL_SetError("selection %zu repeats instance %u", at, instance);
    s->seen[instance] = s->stamp;
    return true;
}

bool instances_select(Instances *s, const Uint32 *visible, size_t count) {
    if (!begin_selection(s, visible, count)) return false;
    for (size_t i = 0; i < count; ++i)
        if (!select_one(s, visible[i], i)) return false;
    if (count) SDL_memcpy(s->visible, visible, count * sizeof(Uint32));
    s->visible_count = (Uint32)count;
    s->regroup = true;
    return true;
}

bool instances_cast(Instances *s, const InstanceCaster *casters, size_t count) {
    if (!begin_selection(s, casters, count)) return false;
    if (!s->shadows) return SDL_SetError("instance casters require a surface session with shadow_size");
    for (size_t i = 0; i < count; ++i) {
        if (!casters[i].faces || casters[i].faces >= 1u << SHADOW_FACES)
            return SDL_SetError("selection %zu has faces %u, not 1 to 63", i, casters[i].faces);
        if (!select_one(s, casters[i].instance, i)) return false;
    }
    if (count) SDL_memcpy(s->casters, casters, count * sizeof(InstanceCaster));
    s->caster_count = (Uint32)count;
    s->regroup = true;
    return true;
}

// Append one instance to the list that starts at batch `start`, extending its last batch
// when the mesh repeats.
static void append(Instances *s, Uint32 *batches, Uint32 start, Uint32 *entries, Uint32 instance) {
    Uint32 mesh = ((const Instance *)s->instances.data)[instance].mesh;
    Batch *last = *batches > start ? &s->batches[*batches - 1] : NULL;
    if (last && last->mesh == mesh) ++last->count;
    else s->batches[(*batches)++] = (Batch){ .mesh = mesh, .first = *entries, .count = 1 };
    ((Uint32 *)s->order.data)[(*entries)++] = instance;
}

static Uint32 blend_of(const Instances *s, Uint32 instance) {
    return s->meshes[((const Instance *)s->instances.data)[instance].mesh].premultiplied;
}

static void group(Instances *s) {
    Uint32 batches = 0, entries = 0, at = 0;
    for (; at < s->visible_count && blend_of(s, s->visible[at]) != BLEND_FULL; ++at)
        if (blend_of(s, s->visible[at]) == BLEND_NONE) append(s, &batches, 0, &entries, s->visible[at]);
    Uint32 start = s->batch_end[DRAW_OPAQUE] = batches;
    for (; at < s->visible_count; ++at)
        if (blend_of(s, s->visible[at]) != BLEND_HALF) append(s, &batches, start, &entries, s->visible[at]);
    start = s->batch_end[DRAW_BLENDED] = batches;
    for (at = 0; at < s->visible_count; ++at)
        if (blend_of(s, s->visible[at]) == BLEND_HALF) append(s, &batches, start, &entries, s->visible[at]);
    s->batch_end[DRAW_HALF] = batches;
    for (int face = 0; face < SHADOW_FACES; ++face) {
        start = batches;
        for (Uint32 i = 0; i < s->caster_count; ++i)
            if (s->casters[i].faces >> face & 1) append(s, &batches, start, &entries, s->casters[i].instance);
        s->batch_end[DRAW_FACES + face] = batches;
    }
    s->order.bytes = entries * sizeof(Uint32);
    s->order.from = s->order.to = 0;
    touch(&s->order, 0, s->order.bytes);
}

static bool stage(const Stream *stream, SDL_GPUDevice *device) {
    if (stream->from == stream->to) return true;
    // Earlier submissions can still read the staging buffer, so always cycle it.
    Uint8 *p = SDL_MapGPUTransferBuffer(device, stream->staging, true);
    if (!p) return false;
    SDL_memcpy(p, stream->data + stream->from, stream->to - stream->from);
    SDL_UnmapGPUTransferBuffer(device, stream->staging);
    return true;
}

bool instances_stage(Instances *s, SDL_GPUDevice *device) {
    if (s->regroup) group(s);
    s->regroup = false;
    return stage(&s->instances, device) && stage(&s->joints, device) && stage(&s->order, device);
}

void instances_copy(const Instances *s, SDL_GPUCommandBuffer *cmd) {
    const Stream *streams[] = { &s->instances, &s->joints, &s->order };
    SDL_GPUCopyPass *pass = NULL;
    for (size_t i = 0; i < SDL_arraysize(streams); ++i) {
        const Stream *stream = streams[i];
        Uint32 bytes = stream->to - stream->from;
        if (!bytes) continue;
        if (!pass) pass = SDL_BeginGPUCopyPass(cmd);
        // A whole replacement can take fresh storage. A partial one must keep the other bytes,
        // and SDL orders it between the earlier frames and this one.
        SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ .transfer_buffer = stream->staging },
            &(SDL_GPUBufferRegion){ .buffer = stream->buffer, .offset = stream->from, .size = bytes },
            bytes == stream->bytes);
    }
    if (pass) SDL_EndGPUCopyPass(pass);
}

void instances_submitted(Instances *s) {
    s->instances.from = s->instances.to = 0;
    s->joints.from = s->joints.to = 0;
    s->order.from = s->order.to = 0;
}
