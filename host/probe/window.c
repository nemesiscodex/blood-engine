#include <SDL3/SDL.h>

// Inspect and poke the only open window, to check that a reload keeps it.
static SDL_Window *only_window(void) {
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    SDL_Window *window = count == 1 ? windows[0] : NULL;
    SDL_free(windows);
    return window;
}

// Write id, x, y, width, height, fullscreen, relative mouse mode and keyboard focus.
bool probe_window(Sint32 *state, size_t count) {
    SDL_Window *window = only_window();
    if (!window || count != 8) return false;
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(window, &x, &y);
    SDL_GetWindowSize(window, &w, &h);
    state[0] = (Sint32)SDL_GetWindowID(window);
    state[1] = x;
    state[2] = y;
    state[3] = w;
    state[4] = h;
    state[5] = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    state[6] = SDL_GetWindowRelativeMouseMode(window);
    state[7] = SDL_GetKeyboardFocus() == window;
    return true;
}

bool probe_fullscreen(bool enabled) {
    SDL_Window *window = only_window();
    return window && SDL_SetWindowFullscreen(window, enabled) && SDL_SyncWindow(window);
}

// Take the window out of sight or bring it back.
bool probe_show(bool shown) {
    SDL_Window *window = only_window();
    return window && (shown ? SDL_ShowWindow(window) : SDL_HideWindow(window)) && SDL_SyncWindow(window);
}

bool probe_push_close(void) {
    SDL_Window *window = only_window();
    if (!window) return false;
    SDL_Event event = { .window = {
        .type = SDL_EVENT_WINDOW_CLOSE_REQUESTED, .windowID = SDL_GetWindowID(window) } };
    return SDL_PushEvent(&event);
}
