#include <SDL3/SDL.h>

// Mono samples a second, and the most that wait for a program that does not read.
enum { SPEECH_RATE = 16000, MAX_WAITING = SPEECH_RATE * 2 };

static SDL_AudioStream *input;

void audio_input_close(void) {
    if (!input) return;
    // This closes the device too.
    SDL_DestroyAudioStream(input);
    input = NULL;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

// The device's name. Lists them anew each time, because they come and go.
size_t audio_input_name(size_t index, char *text, size_t len) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return 0;
    int count = 0;
    SDL_AudioDeviceID *devices = SDL_GetAudioRecordingDevices(&count);
    const char *name = devices && index < (size_t)count ? SDL_GetAudioDeviceName(devices[index]) : NULL;
    size_t bytes = name ? SDL_strlen(name) : 0;
    if (bytes > len) bytes = 0;
    if (bytes) SDL_memcpy(text, name, bytes);
    SDL_free(devices);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return bytes;
}

// An empty name takes the system's own choice, and so does one that is not there.
static SDL_AudioDeviceID find(const char *wanted, size_t len) {
    int count = 0;
    SDL_AudioDeviceID found = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    SDL_AudioDeviceID *devices = len ? SDL_GetAudioRecordingDevices(&count) : NULL;
    for (int i = 0; devices && i < count; ++i) {
        const char *name = SDL_GetAudioDeviceName(devices[i]);
        if (name && SDL_strlen(name) == len && !SDL_memcmp(name, wanted, len)) {
            found = devices[i];
            break;
        }
    }
    SDL_free(devices);
    return found;
}

bool audio_input_open(const char *name, size_t len) {
    if (input || !SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    // SDL converts whatever the device records.
    const SDL_AudioSpec speech = { .format = SDL_AUDIO_S16LE, .channels = 1, .freq = SPEECH_RATE };
    input = SDL_OpenAudioDeviceStream(find(name, len), &speech, NULL, NULL);
    if (input && SDL_ResumeAudioStreamDevice(input)) return true;
    SDL_DestroyAudioStream(input);
    input = NULL;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return false;
}

Sint64 audio_input_read(Uint8 *samples, size_t bytes) {
    if (!input || bytes % 2 || bytes > MAX_WAITING) return -1;
    // Old sound is of no use to anybody. Start again with what comes now.
    if (SDL_GetAudioStreamAvailable(input) > MAX_WAITING && !SDL_ClearAudioStream(input)) return -1;
    return bytes ? SDL_GetAudioStreamData(input, samples, (int)bytes) : 0;
}
