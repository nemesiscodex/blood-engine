#pragma once
#include <SDL3/SDL.h>

// What the host must know about a shader before it can draw depth first. Read from the code
// itself, so that no caller has to declare it.
typedef struct {
    // A fragment shader that writes every covered pixel at the triangle's own depth. False when
    // its code contains a discard, a depth output or a sample mask, even in a branch that never runs.
    bool whole;
    // A vertex shader that declares `invariant gl_Position`, so that two pipelines agree on depth.
    bool invariant;
} ShaderFacts;

// Read checked SPIR-V, or MSL source text when metal is set.
ShaderFacts shader_facts(const Uint8 *code, size_t size, bool metal);
