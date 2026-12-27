#include "facts.h"

// Numbers from the SPIR-V specification.
enum { HEADER_WORDS = 5 };
enum {
    OP_EXECUTION_MODE = 16, OP_DECORATE = 71, OP_MEMBER_DECORATE = 72,
    OP_KILL = 252, OP_TERMINATE_INVOCATION = 4416, OP_DEMOTE_TO_HELPER = 5380,
};
enum { MODE_DEPTH_REPLACING = 12 };
enum { DECORATION_BUILTIN = 11, DECORATION_INVARIANT = 18 };
enum { BUILTIN_POSITION = 0, BUILTIN_SAMPLE_MASK = 20 };

static bool contains(const Uint8 *code, size_t size, const char *text) {
    size_t length = SDL_strlen(text);
    for (size_t i = 0; i + length <= size; ++i)
        if (!SDL_memcmp(code + i, text, length)) return true;
    return false;
}

static ShaderFacts read_msl(const Uint8 *code, size_t size) {
    return (ShaderFacts){
        .whole = !contains(code, size, "discard_fragment") && !contains(code, size, "[[depth(") &&
                 !contains(code, size, "sample_mask"),
        .invariant = contains(code, size, "position, invariant"),
    };
}

// The value or block member that a decoration applies to, and the words after its name.
typedef struct { Uint64 target; const Uint32 *words; Uint32 count; } Decoration;

static bool decoration(const Uint32 *op, Uint32 length, Decoration *out) {
    Uint32 kind = op[0] & 0xffff;
    if (kind != OP_DECORATE && kind != OP_MEMBER_DECORATE) return false;
    Uint32 member = kind == OP_MEMBER_DECORATE; // One more word before the decoration.
    if (length < 3 + member) return false;
    out->target = (Uint64)op[1] << 32 | (member ? op[2] + 1 : 0);
    out->words = op + 2 + member;
    out->count = length - 2 - member;
    return true;
}

static ShaderFacts read_spirv(const Uint32 *words, size_t count) {
    bool whole = true, invariant = false;
    Uint64 position = UINT64_MAX;
    // Decorations come in any order, so find the position first and its invariance second.
    for (int round = 0; round < 2; ++round) {
        Uint32 length;
        for (size_t at = HEADER_WORDS; at < count; at += length) {
            const Uint32 *op = words + at;
            length = op[0] >> 16;
            if (!length || length > count - at) break;
            Uint32 kind = op[0] & 0xffff;
            if (kind == OP_KILL || kind == OP_TERMINATE_INVOCATION || kind == OP_DEMOTE_TO_HELPER) whole = false;
            if (kind == OP_EXECUTION_MODE && length > 2 && op[2] == MODE_DEPTH_REPLACING) whole = false;
            Decoration d;
            if (!decoration(op, length, &d)) continue;
            if (d.words[0] == DECORATION_INVARIANT && d.target == position) invariant = true;
            if (d.words[0] != DECORATION_BUILTIN || d.count < 2) continue;
            if (d.words[1] == BUILTIN_POSITION) position = d.target;
            if (d.words[1] == BUILTIN_SAMPLE_MASK) whole = false;
        }
    }
    return (ShaderFacts){ .whole = whole, .invariant = invariant };
}

ShaderFacts shader_facts(const Uint8 *code, size_t size, bool metal) {
    // SDL_LoadFile aligns its result for any type.
    return metal ? read_msl(code, size) : read_spirv((const Uint32 *)(const void *)code, size / 4);
}
