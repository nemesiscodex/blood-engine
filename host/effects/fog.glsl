// Fog between the camera and RANGE, shared by the compute passes and scene.frag. The including
// file declares `vec4 data[8]`, see Scene.params in scene.blood, and includes bindings.glsl.
#define CAMERA data[4].xyz
#define TIME data[4].w
#define RIGHT data[5].xyz // Scaled to the right edge of the picture at distance 1.
#define UP data[6].xyz
#define FORWARD data[7].xyz
#define PICTURE vec2(data[5].w, data[6].w)

const float RANGE = 40.0;
const int SLICES = 64;

// Position and radius, then color, of each fire.
layout(std430, set=TABLE_SET, binding=TABLE(0)) readonly buffer Lights { vec4 lights[]; };

// Slices get thicker with distance, where the eye resolves less.
float distance_at(float slice) { return RANGE * slice * slice; }
float slice_at(float distance) { return sqrt(clamp(distance / RANGE, 0.0, 1.0)); }

// From the camera to the plane one unit ahead, through a point of the picture from its top left.
vec3 ray(vec2 uv) { return FORWARD + RIGHT * (uv.x * 2.0 - 1.0) + UP * (1.0 - uv.y * 2.0); }

float corner(ivec3 p) {
    uvec3 q = uvec3(p) * uvec3(1597334673u, 3812015801u, 2798796415u);
    return float((q.x ^ q.y ^ q.z) * 1597334673u) / 4294967295.0;
}

float noise(vec3 p) {
    ivec3 i = ivec3(floor(p));
    vec3 f = p - vec3(i);
    f = f * f * (3.0 - 2.0 * f);
    vec4 near = vec4(corner(i), corner(i + ivec3(1, 0, 0)), corner(i + ivec3(0, 1, 0)), corner(i + ivec3(1, 1, 0)));
    vec4 far = vec4(corner(i + ivec3(0, 0, 1)), corner(i + ivec3(1, 0, 1)), corner(i + ivec3(0, 1, 1)), corner(i + ivec3(1, 1, 1)));
    vec4 z = mix(near, far, f.z);
    vec2 y = mix(z.xy, z.zw, f.y);
    return mix(y.x, y.y, f.x);
}

vec3 firelight(vec3 p) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 2; ++i) {
        vec3 to = lights[2 * i].xyz - p;
        sum += lights[2 * i + 1].rgb / (lights[2 * i].w + dot(to, to));
    }
    return sum;
}

// Light that one unit of fog sends to the camera, and how much it blocks.
vec4 fog(vec3 p) {
    float drift = 0.6 * noise(p * 0.55 + vec3(0.15, 0.0, 0.05) * TIME) + 0.4 * noise(p * 1.7 - vec3(0.0, 0.1, 0.0) * TIME);
    float thick = 0.2 * exp(-0.7 * max(p.y, 0.0)) * smoothstep(0.3, 0.75, drift) + 0.006;
    return vec4((firelight(p) * 0.16 + vec3(0.016, 0.024, 0.04)) * thick, thick);
}

// Add a stretch of fog behind what sum already holds: light in rgb, the share that passes in a.
vec4 behind(vec4 sum, vec4 cell, float stretch) {
    float passes = exp(-cell.a * stretch);
    return vec4(sum.rgb + sum.a * cell.rgb / cell.a * (1.0 - passes), sum.a * passes);
}
