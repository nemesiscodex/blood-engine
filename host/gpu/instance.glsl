// Inputs of the vertex shaders that Gpu.meshes loads. Include this file after #version.
// Compile the same source twice, without SKINNED for instanced.vert and with -DSKINNED for
// skinned.vert. Do the same for shadow_instanced.vert and shadow_skinned.vert.
// Locations 0 to 3, uniform set 1 and every fragment input stay as in surface.vert.
#ifndef BLOOD_INSTANCE_GLSL
#define BLOOD_INSTANCE_GLSL

// Metal numbers storage buffers after the one uniform buffer. Pass -DMSL before spirv-cross.
#ifdef MSL
#define INSTANCE_BINDING 1
#else
#define INSTANCE_BINDING 0
#endif

// Matches gpu.Instance. The transform is row-major, three rows of four.
struct Instance { float transform[12]; float values[4]; uint mesh; uint first_joint; };
layout(std430, set=0, binding=INSTANCE_BINDING) readonly buffer Instances { Instance instances[]; };
layout(location=4) in uint instance_index;

#ifdef SKINNED
layout(std430, set=0, binding=INSTANCE_BINDING + 1) readonly buffer Joints { vec4 joint_rows[]; };
layout(location=5) in uvec4 skin_joints;
layout(location=6) in vec4 skin_weights;
#endif

// The four caller-defined numbers of this instance.
vec4 instance_values() {
    return vec4(instances[instance_index].values[0], instances[instance_index].values[1],
        instances[instance_index].values[2], instances[instance_index].values[3]);
}

// Model to world, after the weighted joints when SKINNED. Each column holds one matrix row,
// so transform a point with vec4(point, 1) * m and a direction with vec4(direction, 0) * m.
mat3x4 instance_transform() {
    mat3x4 world;
    for (int row = 0; row < 3; ++row)
        world[row] = vec4(instances[instance_index].transform[4 * row], instances[instance_index].transform[4 * row + 1],
            instances[instance_index].transform[4 * row + 2], instances[instance_index].transform[4 * row + 3]);
#ifdef SKINNED
    uint base = 3 * instances[instance_index].first_joint;
    mat3x4 skin = mat3x4(0);
    for (int i = 0; i < 4; ++i) {
        uint at = base + 3 * skin_joints[i];
        skin += skin_weights[i] * mat3x4(joint_rows[at], joint_rows[at + 1], joint_rows[at + 2]);
    }
    for (int row = 0; row < 3; ++row)
        world[row] = vec4(0, 0, 0, world[row].w) + skin * world[row].xyz;
#endif
    return world;
}

// Cofactor transform, also correct for uneven scale. Normalize the result.
// For a reflection paired with reversed indices, negate this result first.
vec3 instance_normal(mat3x4 m, vec3 normal) {
    return vec3(dot(cross(m[1].xyz, m[2].xyz), normal), dot(cross(m[2].xyz, m[0].xyz), normal),
        dot(cross(m[0].xyz, m[1].xyz), normal));
}

#endif
