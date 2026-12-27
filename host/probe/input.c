#include <SDL3/SDL.h>

// Queue events for the only open window, as an SDL video driver would.
static bool push(SDL_Event *event) {
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    // Key and wheel events both keep the window ID in the common window event position.
    if (count == 1) event->window.windowID = SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    return count == 1 && SDL_PushEvent(event);
}

bool probe_push_digit(Uint32 digit, bool repeat) {
    SDL_Event event = { .key = {
        .type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_1 + digit - 1,
        .key = SDLK_1 + digit - 1, .down = true, .repeat = repeat } };
    return push(&event);
}

// Queued events do not change SDL's keyboard state, so translate a local one.
Uint32 gpu_held_keys(const bool *held);
Uint32 probe_held_tab(bool down) {
    bool held[SDL_SCANCODE_COUNT] = { [SDL_SCANCODE_TAB] = down };
    return gpu_held_keys(held);
}

bool probe_push_tab(bool down, bool repeat) {
    SDL_Event event = { .key = {
        .type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, .scancode = SDL_SCANCODE_TAB,
        .key = SDLK_TAB, .down = down, .repeat = repeat } };
    return push(&event);
}

bool probe_push_wheel(float x, float y, bool flipped) {
    SDL_Event event = { .wheel = {
        .type = SDL_EVENT_MOUSE_WHEEL, .x = x, .y = y,
        .direction = flipped ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL } };
    return push(&event);
}
