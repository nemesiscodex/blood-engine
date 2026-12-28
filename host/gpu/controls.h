#pragma once
#include <SDL3/SDL.h>

// What a settings screen, a text field and a gamepad need beyond the key masks: every physical
// key by its code, the pointer, typed text and pads. One window, one main thread.

// Forget everything and close the pads.
void controls_close(void);
// Start a poll: the lists of presses and the typed text belong to the last one only.
void controls_begin(void);
// Take one event. The caller has already dropped those of other windows, which pads do not name.
void controls_event(const SDL_Event *event);
bool controls_pad_event(const SDL_Event *event);
// The largest place of the frame's shape in the middle of a window. A window that misses the
// shape by less than a pixel is filled.
SDL_Rect fit_frame(Uint32 width, Uint32 height, Uint32 w, Uint32 h);
// End a poll. Without focus nothing is held and the pointer keeps its place.
void controls_end(SDL_Window *window, Uint32 width, Uint32 height);
