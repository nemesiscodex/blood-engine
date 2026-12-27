// C entry points for the BC7 encoder and decoder in bc7enc/. Pixels arrive as whole 4x4
// blocks of 16 RGBA pixels, 64 bytes each, and leave as 16 bytes each.

// Separate multiplies and adds, so that every CPU makes the same choices. This covers the
// encoder only as part of this file.
#pragma clang fp contract(off)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "bc7enc/bc7enc.cpp"
#include "bc7enc/bc7decomp.cpp"
#pragma clang diagnostic pop

extern "C" bool compress_encode(uint32_t quality, const uint8_t *pixels, size_t pixel_bytes,
                                uint8_t *blocks, size_t block_bytes) {
    if (quality > 2 || pixel_bytes % 64 || block_bytes != pixel_bytes / 4) return false;
    static const struct { uint32_t uber, partitions; } settings[] = { { 0, 16 }, { 1, 64 }, { 4, 64 } };
    bc7enc_compress_block_init();
    bc7enc_compress_block_params params;
    bc7enc_compress_block_params_init(&params);
    // Weigh all channels alike: the shader decides what each one means.
    bc7enc_compress_block_params_init_linear_weights(&params);
    params.m_uber_level = settings[quality].uber;
    params.m_max_partitions = settings[quality].partitions;
    for (size_t i = 0; i < block_bytes; i += 16) bc7enc_compress_block(blocks + i, pixels + 4 * i, &params);
    return true;
}

extern "C" bool compress_decode(const uint8_t *blocks, size_t block_bytes, uint8_t *pixels, size_t pixel_bytes) {
    if (block_bytes % 16 || pixel_bytes != block_bytes * 4) return false;
    for (size_t i = 0; i < block_bytes; i += 16) {
        bc7decomp::color_rgba block[16];
        if (!bc7decomp::unpack_bc7(blocks + i, block)) return false;
        memcpy(pixels + 4 * i, block, sizeof(block));
    }
    return true;
}
