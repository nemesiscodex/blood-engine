#ifndef BLOOD_WORLD_SURFACE_GLSL
#define BLOOD_WORLD_SURFACE_GLSL

// Triplanar blend weights from world-space geometric normal (nonzero, unnormalized ok).
// sharpness >= 1.0 (e.g. 4.0..8.0). Returns non-negative weights summing to 1.
vec3 ws_triplanar_weights(vec3 world_normal, float sharpness) {
    vec3 a = abs(world_normal);
    vec3 w = pow(a / max(max(a.x, a.y), a.z), vec3(max(sharpness, 1.0)));
    return w / (w.x + w.y + w.z);
}

// World-space triplanar texture sample with constant texel density (tile_per_meter = 1 / metres_per_tile).
// Uses explicit X/Y/Z projections so non-uniform instance scale never stretches UVs.
vec4 ws_triplanar_sample(sampler2DArray tex, float layer, vec3 world_pos, vec3 weights, float tile_per_meter) {
    vec3 p = world_pos * tile_per_meter;
    vec4 sx = texture(tex, vec3(p.zy, layer));
    vec4 sy = texture(tex, vec3(p.xz, layer));
    vec4 sz = texture(tex, vec3(p.xy, layer));
    return sx * weights.x + sy * weights.y + sz * weights.z;
}

// World-space triplanar normal perturbation (UDN/Whiteout blend) for RG-encoded tangent normals
// (works identically for BC5 and RGBA8 normal maps; reconstructs Z from XY).
vec3 ws_triplanar_normal(sampler2DArray norm_tex, float layer, vec3 world_pos, vec3 world_normal,
                         vec3 weights, float tile_per_meter, float strength) {
    vec3 n = normalize(world_normal);
    vec3 p = world_pos * tile_per_meter;
    vec2 tx = (texture(norm_tex, vec3(p.zy, layer)).rg * 2.0 - 1.0) * strength;
    vec2 ty = (texture(norm_tex, vec3(p.xz, layer)).rg * 2.0 - 1.0) * strength;
    vec2 tz = (texture(norm_tex, vec3(p.xy, layer)).rg * 2.0 - 1.0) * strength;
    vec3 z = sqrt(max(vec3(0.0), 1.0 - vec3(dot(tx, tx), dot(ty, ty), dot(tz, tz))));
    vec3 s = vec3(n.x < 0.0 ? -1.0 : 1.0, n.y < 0.0 ? -1.0 : 1.0, n.z < 0.0 ? -1.0 : 1.0);
    // Whiteout swizzle into world space preserving face sign.
    vec3 nx = vec3(n.x * z.x, tx.y + n.y, tx.x * s.x + n.z);
    vec3 ny = vec3(ty.x + n.x, n.y * z.y, ty.y * s.y + n.z);
    vec3 nz = vec3(tz.x * s.z + n.x, tz.y + n.y, n.z * z.z);
    vec3 blended = nx * weights.x + ny * weights.y + nz * weights.z;
    return dot(blended, blended) > 1e-10 ? normalize(blended) : n;
}

// Caller-supplied mask parameters (4 vec4s; fits in Gpu.params or a Gpu.tables slot).
struct WsMaskParams {
    vec4 moss;   // (slope_min, slope_max, elev_max, elev_fade)  -- elev_fade <= 0 disables elevation cap
    vec4 snow;   // (slope_min, slope_max, elev_min, elev_fade)  -- elev_fade <= 0 disables snow
    vec4 wet;    // (water_level, band_height, slope_bias, strength) -- strength <= 0 disables wetness
    vec4 detail; // (tile_per_meter, breakup_amp, triplanar_sharpness, debug_mix)
};

struct WsMasks {
    float moss;  // 0..1
    float snow;  // 0..1
    float wet;   // 0..1
};

// Automatic slope + elevation masks for moss, snow, and wetness.
// `up` is vec3(0,1,0) for Y-up games or vec3(0,0,1) for Z-up games.
// `breakup01` is caller-provided world-space noise in [0, 1] (0.5 = neutral).
// Precedence: wet suppresses snow; snow suppresses moss. All visual colors/roughness stay in the game shader.
WsMasks ws_surface_masks(vec3 world_pos, vec3 world_normal, vec3 up, float breakup01, WsMaskParams p) {
    float h = dot(world_pos, up);
    float slope = clamp(dot(normalize(world_normal), up), -1.0, 1.0);
    float jitter = (breakup01 - 0.5) * p.detail.y;

    float wet = 0.0;
    if (p.wet.w > 0.0) {
        float band = max(p.wet.y, 1e-4);
        float submerged = 1.0 - smoothstep(p.wet.x, p.wet.x + band, h + jitter * band - p.wet.z * (1.0 - max(slope, 0.0)));
        wet = clamp(submerged * p.wet.w, 0.0, 1.0);
    }

    float snow = 0.0;
    if (p.snow.w > 0.0) {
        float s_slope = smoothstep(p.snow.x, max(p.snow.y, p.snow.x + 1e-4), slope + jitter * 0.35);
        float s_elev  = smoothstep(p.snow.z, p.snow.z + p.snow.w, h + jitter * p.snow.w);
        snow = s_slope * s_elev * (1.0 - wet);
    }

    float m_slope = smoothstep(p.moss.x, max(p.moss.y, p.moss.x + 1e-4), slope + jitter * 0.35);
    float m_elev  = p.moss.w > 0.0 ? (1.0 - smoothstep(p.moss.z - p.moss.w, p.moss.z, h + jitter * p.moss.w)) : 1.0;
    float moss = clamp(m_slope * m_elev * (1.0 - snow), 0.0, 1.0);

    return WsMasks(moss, snow, wet);
}

// Deterministic high-contrast debug tint per copy index (0-based), zero lookup tables.
vec3 ws_debug_copy_tint(float copy_id) {
    float h = fract(copy_id * 0.61803398875 + 0.13);
    vec3 k = clamp(abs(fract(vec3(h) + vec3(0.0, 2.0/3.0, 1.0/3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
    return mix(vec3(0.22), vec3(0.95), k);
}

#endif
