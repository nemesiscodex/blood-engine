#include "controls.h"

enum { MOUSE_CODES = 512, MAX_PRESSES = 32, MAX_PADS = 8, TEXT_BYTES = 256 };
enum { AXES = 6, LEFT_TRIGGER_BIT = 30, RIGHT_TRIGGER_BIT = 31 };

// A trigger counts as a button from an eighth of its travel. It lets go a little lower, so that a
// finger resting at the edge does not press again and again.
static const float TRIGGER_DOWN = 0.125f, TRIGGER_UP = 0.08f;

static struct {
    Uint32 codes[MAX_PRESSES], count;
    bool held[SDL_SCANCODE_COUNT];
    Uint32 buttons; // Mouse buttons held, bit N - 1 for SDL button N.
    float x, y;     // In target pixels.
    char text[TEXT_BYTES];
    size_t text_len;
    bool pads_open;
    SDL_Gamepad *pads[MAX_PADS];
    float axes[AXES];
    Uint32 pad_held, pad_pressed;
} controls;

static void press(Uint32 code) {
    if (controls.count < MAX_PRESSES) controls.codes[controls.count++] = code;
}

static void add_text(const char *text) {
    size_t len = SDL_strlen(text);
    // A list that is full drops whole events, so it never ends inside a character.
    if (controls.text_len + len > TEXT_BYTES) return;
    SDL_memcpy(controls.text + controls.text_len, text, len);
    controls.text_len += len;
}

static void open_pad(SDL_JoystickID id) {
    for (int i = 0; i < MAX_PADS; ++i)
        if (controls.pads[i] && SDL_GetGamepadID(controls.pads[i]) == id) return;
    for (int i = 0; i < MAX_PADS; ++i) {
        if (controls.pads[i]) continue;
        controls.pads[i] = SDL_OpenGamepad(id);
        return;
    }
}

static void close_pad(SDL_JoystickID id) {
    for (int i = 0; i < MAX_PADS; ++i) {
        if (!controls.pads[i] || SDL_GetGamepadID(controls.pads[i]) != id) continue;
        SDL_CloseGamepad(controls.pads[i]);
        controls.pads[i] = NULL;
    }
}

static float axis_value(Sint16 raw) { return SDL_max(-1.0f, raw / 32767.0f); }

static Uint32 trigger_bit(int axis) {
    return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? 1u << LEFT_TRIGGER_BIT
         : axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ? 1u << RIGHT_TRIGGER_BIT : 0;
}

bool controls_pad_event(const SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED: if (controls.pads_open) open_pad(e->gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_REMOVED: close_pad(e->gdevice.which); return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: controls.pad_pressed |= 1u << e->gbutton.button; return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        Uint32 bit = trigger_bit(e->gaxis.axis);
        float value = axis_value(e->gaxis.value);
        // Follow the trigger through the poll, so a quick pull and release is still one press.
        if (bit && value >= TRIGGER_DOWN && !(controls.pad_held & bit)) {
            controls.pad_held |= bit;
            controls.pad_pressed |= bit;
        } else if (bit && value < TRIGGER_UP) {
            controls.pad_held &= ~bit;
        }
        return true;
    }
    default: return e->type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && e->type < SDL_EVENT_FINGER_DOWN;
    }
}

void controls_event(const SDL_Event *e) {
    if (e->type == SDL_EVENT_KEY_DOWN) {
        if (!e->key.repeat) press(e->key.scancode);
        if (e->key.scancode == SDL_SCANCODE_BACKSPACE) add_text("\b");
    } else if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        press(MOUSE_CODES + e->button.button);
    } else if (e->type == SDL_EVENT_TEXT_INPUT) {
        add_text(e->text.text);
    }
}

void controls_begin(void) {
    controls.count = 0;
    controls.text_len = 0;
    controls.pad_pressed = 0;
}

static void read_pads(void) {
    Uint32 triggers = controls.pad_held & (1u << LEFT_TRIGGER_BIT | 1u << RIGHT_TRIGGER_BIT);
    Uint32 held = 0;
    SDL_zeroa(controls.axes);
    for (int i = 0; i < MAX_PADS; ++i) {
        if (!controls.pads[i]) continue;
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < LEFT_TRIGGER_BIT; ++b)
            if (SDL_GetGamepadButton(controls.pads[i], b)) held |= 1u << b;
        // Of several pads, each axis follows the one pushed furthest.
        for (int a = 0; a < AXES; ++a) {
            float value = axis_value(SDL_GetGamepadAxis(controls.pads[i], a));
            if (SDL_fabsf(value) > SDL_fabsf(controls.axes[a])) controls.axes[a] = value;
        }
    }
    if (controls.axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] < TRIGGER_UP) triggers &= ~(1u << LEFT_TRIGGER_BIT);
    if (controls.axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] < TRIGGER_UP) triggers &= ~(1u << RIGHT_TRIGGER_BIT);
    controls.pad_held = held | triggers;
}

SDL_Rect fit_frame(Uint32 width, Uint32 height, Uint32 w, Uint32 h) {
    SDL_Rect at = { 0, 0, (int)w, (int)h };
    Uint32 wide = (Uint32)(((Uint64)h * width + height / 2) / height), tall = (Uint32)(((Uint64)w * height + width / 2) / width);
    if (wide < w && w - wide > 1) at.w = (int)SDL_max(wide, 1), at.x = ((int)w - at.w) / 2;
    else if (tall < h && h - tall > 1) at.h = (int)SDL_max(tall, 1), at.y = ((int)h - at.h) / 2;
    return at;
}

void controls_end(SDL_Window *window, Uint32 width, Uint32 height) {
    read_pads();
    if (SDL_GetKeyboardFocus() != window) {
        SDL_zeroa(controls.held);
        controls.buttons = 0;
        return;
    }
    SDL_memcpy(controls.held, SDL_GetKeyboardState(NULL), sizeof(controls.held));
    float x, y;
    controls.buttons = SDL_GetMouseState(&x, &y);
    int w = 0, h = 0;
    // In the frame's own pixels. Over a black bar that is outside it.
    if (SDL_GetWindowSize(window, &w, &h) && w > 0 && h > 0) {
        SDL_Rect at = fit_frame(width, height, (Uint32)w, (Uint32)h);
        controls.x = (x - at.x) * width / at.w;
        controls.y = (y - at.y) * height / at.h;
    }
}

void controls_close(void) {
    for (int i = 0; i < MAX_PADS; ++i)
        if (controls.pads[i]) SDL_CloseGamepad(controls.pads[i]);
    if (controls.pads_open) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_zero(controls);
}

Uint32 gpu_pressed_codes(Uint32 *codes, size_t len) {
    size_t count = SDL_min(controls.count, len);
    if (count) SDL_memcpy(codes, controls.codes, count * sizeof(*codes));
    return (Uint32)count;
}

bool gpu_code_held(Uint32 code) {
    if (code < SDL_SCANCODE_COUNT) return controls.held[code];
    return code > MOUSE_CODES && code <= MOUSE_CODES + 32 && (controls.buttons >> (code - MOUSE_CODES - 1) & 1);
}

float gpu_pointer_x(void) { return controls.x; }
float gpu_pointer_y(void) { return controls.y; }

Uint64 gpu_typed(Uint8 *utf8, size_t len) {
    if (len < controls.text_len) return 0;
    if (controls.text_len) SDL_memcpy(utf8, controls.text, controls.text_len);
    return controls.text_len;
}

Uint64 gpu_paste(Uint8 *utf8, size_t len) {
    char *text = SDL_GetClipboardText();
    size_t size = text ? SDL_strlen(text) : 0;
    if (size > len) size = 0;
    if (size) SDL_memcpy(utf8, text, size);
    SDL_free(text);
    return size;
}

bool gpu_copy(const Uint8 *utf8, size_t len) {
    char *text = SDL_malloc(len + 1);
    if (!text) return false;
    if (len) SDL_memcpy(text, utf8, len);
    text[len] = 0;
    bool done = SDL_strlen(text) == len && SDL_SetClipboardText(text);
    SDL_free(text);
    return done;
}

bool gpu_pads(bool enabled) {
    if (enabled == controls.pads_open) return true;
    if (!enabled) {
        for (int i = 0; i < MAX_PADS; ++i) {
            if (controls.pads[i]) SDL_CloseGamepad(controls.pads[i]);
            controls.pads[i] = NULL;
        }
        controls.pad_held = controls.pad_pressed = 0;
        SDL_zeroa(controls.axes);
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        controls.pads_open = false;
        return true;
    }
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) return false;
    controls.pads_open = true;
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) open_pad(ids[i]);
    SDL_free(ids);
    return true;
}

bool gpu_pad_axes(float *axes, size_t len) {
    if (len != AXES) return SDL_SetError("a gamepad has %d axes", AXES);
    SDL_memcpy(axes, controls.axes, sizeof(controls.axes));
    for (int i = 0; i < MAX_PADS; ++i)
        if (controls.pads[i]) return true;
    return false;
}

Uint32 gpu_pad_held(void) { return controls.pad_held; }
Uint32 gpu_pad_pressed(void) { return controls.pad_pressed; }
