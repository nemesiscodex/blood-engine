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

bool probe_push_key(Uint32 scancode, bool repeat) {
    SDL_Event event = { .key = {
        .type = SDL_EVENT_KEY_DOWN, .scancode = scancode, .down = true, .repeat = repeat } };
    return push(&event);
}

bool probe_push_button(Uint32 button) {
    SDL_Event event = { .button = {
        .type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = (Uint8)button, .down = true, .clicks = 1 } };
    return push(&event);
}

// The queue keeps the pointer, so the text must outlive the event.
bool probe_push_text(Uint32 which) {
    static const char *const texts[] = { "a", "\xc3\xa9", "0123456789012345678901234567890123456789012345678901234567890123" };
    SDL_Event event = { .text = { .type = SDL_EVENT_TEXT_INPUT, .text = texts[which] } };
    return push(&event);
}

// A gamepad made of nothing but SDL's own virtual device.
static SDL_JoystickID virtual_id;
static SDL_Joystick *virtual_pad;

bool probe_attach_pad(void) {
    // Virtual pads report without focus only when asked to.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Probe pad";
    virtual_id = SDL_AttachVirtualJoystick(&desc);
    virtual_pad = virtual_id ? SDL_OpenJoystick(virtual_id) : NULL;
    if (!virtual_pad) return false;
    // A trigger rests at its smallest value.
    return SDL_SetJoystickVirtualAxis(virtual_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN) &&
           SDL_SetJoystickVirtualAxis(virtual_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
}

bool probe_pad_button(Uint32 button, bool down) { return SDL_SetJoystickVirtualButton(virtual_pad, (int)button, down); }

// A trigger's raw axis runs over the whole range, a stick's too. SDL maps the trigger to 0 to 1.
bool probe_pad_axis(Uint32 axis, float value) {
    bool trigger = axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    float raw = trigger ? value * 65535.0f - 32768.0f : value * 32767.0f;
    return SDL_SetJoystickVirtualAxis(virtual_pad, (int)axis, (Sint16)raw);
}

// Buttons and axes reach the queue when SDL next looks at its joysticks.
void probe_pad_settle(void) { SDL_UpdateJoysticks(); }

bool probe_detach_pad(void) {
    SDL_CloseJoystick(virtual_pad);
    virtual_pad = NULL;
    return SDL_DetachVirtualJoystick(virtual_id);
}

// The place the host gives a frame in a window of another size.
SDL_Rect fit_frame(Uint32 width, Uint32 height, Uint32 w, Uint32 h);

Uint64 probe_fit(Uint32 width, Uint32 height, Uint32 w, Uint32 h) {
    SDL_Rect at = fit_frame(width, height, w, h);
    return (Uint64)at.x << 48 | (Uint64)at.y << 32 | (Uint64)at.w << 16 | (Uint64)at.h;
}
