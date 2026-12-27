// Edge-aware upscaling (EASU) and contrast-adaptive sharpening (RCAS), adapted from ffx_fsr1.h
// v1.20210629 in https://github.com/GPUOpen-Effects/FidelityFX-FSR. Changes: plain GLSL, exact
// reciprocals, guarded divisions and the curve below, which lets both filters read HDR colors.
//
// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

layout(set=2,binding=0) uniform sampler2D image;
layout(set=3,binding=0) uniform Upscale { vec2 target; float sharpness; float small_floats; };

// The filters expect values from 0 to 1 in perceptual steps. This maps any HDR value there.
const float BRIGHTEST = 60000.0; // Fits every scene format.
vec4 curve(vec4 c) { c = clamp(c, 0.0, BRIGHTEST); return sqrt(c / (1.0 + c)); }
vec3 uncurve(vec3 c) { c *= c; return min(c / max(1.0 - c, 1.0 / BRIGHTEST), BRIGHTEST); }

// Some GPUs round down when they store RG11B10F. Two more passes would then darken the picture
// by up to two percent, so round to its 6, 6 and 5 bits of mantissa here.
vec3 stored(vec3 c) {
    const uvec3 half_step = uvec3(1u << 16, 1u << 16, 1u << 17);
    return small_floats > 0.5 ? uintBitsToFloat((floatBitsToUint(c) + half_step) & ~(half_step * 2u - 1u)) : c;
}

float luma2(vec3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }

// Add one texel to the color and weight sums. The kernel approximates lanczos2 without sin.
void easu_tap(inout vec3 color, inout float weight, vec2 offset, vec2 dir, vec2 len, float lobe, float clip, vec3 c) {
    vec2 v = vec2(dot(offset, dir), dot(offset, vec2(-dir.y, dir.x))) * len;
    float d2 = min(dot(v, v), clip);
    float base = 2.0 / 5.0 * d2 - 1.0;
    float window = lobe * d2 - 1.0;
    base = 25.0 / 16.0 * base * base - (25.0 / 16.0 - 1.0);
    float w = base * window * window;
    color += c * w;
    weight += w;
}

// Add the gradient around texel c, with neighbors a above, b left, d right and e below.
void easu_set(inout vec2 dir, inout float len, float w, float a, float b, float c, float d, float e) {
    vec2 across = vec2(d - b, e - a);
    vec2 steepest = max(vec2(abs(d - c), abs(e - c)), vec2(abs(c - b), abs(c - a)));
    vec2 l = clamp(abs(across) / max(steepest, 1e-6), 0.0, 1.0);
    dir += across * w;
    len += dot(l * l, vec2(w));
}

// Upscaled color of one target pixel, from the 12 texels around it.
vec3 easu(vec2 pixel) {
    vec2 size = vec2(textureSize(image, 0));
    vec2 pp = (pixel + 0.5) * size / target - 0.5;
    vec2 fp = floor(pp);
    pp -= fp;
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    // Each gather returns bottom left, bottom right, top right and top left.
    vec2 p0 = (fp + vec2(1, -1)) / size, p1 = (fp + vec2(0, 1)) / size;
    vec2 p2 = (fp + vec2(2, 1)) / size, p3 = (fp + vec2(1, 3)) / size;
    mat3x4 bc = mat3x4(curve(textureGather(image, p0, 0)), curve(textureGather(image, p0, 1)), curve(textureGather(image, p0, 2)));
    mat3x4 ijfe = mat3x4(curve(textureGather(image, p1, 0)), curve(textureGather(image, p1, 1)), curve(textureGather(image, p1, 2)));
    mat3x4 klhg = mat3x4(curve(textureGather(image, p2, 0)), curve(textureGather(image, p2, 1)), curve(textureGather(image, p2, 2)));
    mat3x4 on = mat3x4(curve(textureGather(image, p3, 0)), curve(textureGather(image, p3, 1)), curve(textureGather(image, p3, 2)));
#define TEXEL(m, i) vec3(m[0][i], m[1][i], m[2][i])
    vec3 b = TEXEL(bc, 0), c = TEXEL(bc, 1);
    vec3 i = TEXEL(ijfe, 0), j = TEXEL(ijfe, 1), f = TEXEL(ijfe, 2), e = TEXEL(ijfe, 3);
    vec3 k = TEXEL(klhg, 0), l = TEXEL(klhg, 1), h = TEXEL(klhg, 2), g = TEXEL(klhg, 3);
    vec3 o = TEXEL(on, 2), n = TEXEL(on, 3);
#undef TEXEL
    float bL = luma2(b), cL = luma2(c), eL = luma2(e), fL = luma2(f), gL = luma2(g), hL = luma2(h);
    float iL = luma2(i), jL = luma2(j), kL = luma2(k), lL = luma2(l), nL = luma2(n), oL = luma2(o);

    // Direction and strength of the edge, bilinear between the four nearest texels.
    vec2 dir = vec2(0);
    float len = 0.0;
    easu_set(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    easu_set(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    easu_set(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    easu_set(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    float squared = dot(dir, dir);
    dir = squared < 1.0 / 32768.0 ? vec2(1, 0) : dir * inversesqrt(squared);
    len *= 0.5;
    len *= len;
    // Stretch the kernel along the edge and narrow it across.
    float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lobe = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clip = 1.0 / lobe;

    vec3 color = vec3(0);
    float weight = 0.0;
    easu_tap(color, weight, vec2(0, -1) - pp, dir, len2, lobe, clip, b);
    easu_tap(color, weight, vec2(1, -1) - pp, dir, len2, lobe, clip, c);
    easu_tap(color, weight, vec2(-1, 1) - pp, dir, len2, lobe, clip, i);
    easu_tap(color, weight, vec2(0, 1) - pp, dir, len2, lobe, clip, j);
    easu_tap(color, weight, vec2(0, 0) - pp, dir, len2, lobe, clip, f);
    easu_tap(color, weight, vec2(-1, 0) - pp, dir, len2, lobe, clip, e);
    easu_tap(color, weight, vec2(1, 1) - pp, dir, len2, lobe, clip, k);
    easu_tap(color, weight, vec2(2, 1) - pp, dir, len2, lobe, clip, l);
    easu_tap(color, weight, vec2(2, 0) - pp, dir, len2, lobe, clip, h);
    easu_tap(color, weight, vec2(1, 0) - pp, dir, len2, lobe, clip, g);
    easu_tap(color, weight, vec2(1, 2) - pp, dir, len2, lobe, clip, o);
    easu_tap(color, weight, vec2(0, 2) - pp, dir, len2, lobe, clip, n);
    // Stay within the four nearest texels, so that no halo appears.
    vec3 low = min(min(f, g), min(j, k)), high = max(max(f, g), max(j, k));
    return stored(uncurve(clamp(color / weight, low, high)));
}

vec3 rcas_load(ivec2 at) {
    return curve(texelFetch(image, clamp(at, ivec2(0), textureSize(image, 0) - 1), 0)).rgb;
}

// Sharpened color of one pixel, as far as its four neighbors allow without clipping.
vec3 rcas(ivec2 at) {
    vec3 b = rcas_load(at + ivec2(0, -1)), d = rcas_load(at + ivec2(-1, 0)), e = rcas_load(at);
    vec3 f = rcas_load(at + ivec2(1, 0)), h = rcas_load(at + ivec2(0, 1));
    vec3 low = min(min(b, d), min(f, h)), high = max(max(b, d), max(f, h));
    vec3 hit_low = min(low, e) / max(4.0 * high, 1e-6);
    vec3 hit_high = (1.0 - max(high, e)) / min(4.0 * low - 4.0, -1e-6);
    vec3 lobes = max(-hit_low, hit_high);
    float lobe = max(-(0.25 - 1.0 / 16.0), min(max(lobes.r, max(lobes.g, lobes.b)), 0.0)) * sharpness;
    return stored(uncurve(clamp((lobe * (b + d + f + h) + e) / (4.0 * lobe + 1.0), 0.0, 1.0)));
}
