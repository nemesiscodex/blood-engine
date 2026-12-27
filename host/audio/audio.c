#include <SDL3/SDL.h>

enum { VOICES = 4, RATE = 48000, MAX_FRAMES = 3 * RATE };

static struct {
    SDL_AudioDeviceID device;
    SDL_AudioStream *voices[VOICES];
} output;

void audio_close(void) {
    if (!output.device) return;
    SDL_CloseAudioDevice(output.device);
    for (int i = 0; i < VOICES; ++i)
        if (output.voices[i]) SDL_DestroyAudioStream(output.voices[i]);
    SDL_zero(output);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

bool audio_open(void) {
    if (output.device || !SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    const SDL_AudioSpec pcm = { .format = SDL_AUDIO_S16LE, .channels = 2, .freq = RATE };
    output.device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &pcm);
    if (!output.device) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    // SDL mixes the streams. Leave half the range free even at full overlap.
    for (int i = 0; i < VOICES; ++i) {
        output.voices[i] = SDL_CreateAudioStream(&pcm, NULL);
        if (!output.voices[i] || !SDL_SetAudioStreamGain(output.voices[i], 0.5f / VOICES))
            goto fail;
    }
    if (SDL_BindAudioStreams(output.device, output.voices, VOICES)) return true;
fail:
    audio_close();
    return false;
}

static bool play(const Uint8 *samples, size_t bytes, int channels) {
    const size_t frame = channels * sizeof(Sint16);
    if (!output.device || !samples || !bytes || bytes % frame || bytes > MAX_FRAMES * frame)
        return false;
    const SDL_AudioSpec pcm = { .format = SDL_AUDIO_S16LE, .channels = channels, .freq = RATE };
    for (int i = 0; i < VOICES; ++i) {
        SDL_AudioStream *voice = output.voices[i];
        if (SDL_GetAudioStreamQueued(voice) != 0) continue;
        // The voice's last cue may have had the other channel count.
        if (!SDL_SetAudioStreamFormat(voice, &pcm, NULL)) return false;
        // Put copies the slice. Flush makes the last samples available when resampling.
        if (SDL_PutAudioStreamData(voice, samples, (int)bytes) && SDL_FlushAudioStream(voice))
            return true;
        SDL_ClearAudioStream(voice);
        return false;
    }
    return false;
}

bool audio_play(const Uint8 *samples, size_t bytes) {
    return play(samples, bytes, 1);
}

bool audio_play_stereo(const Uint8 *samples, size_t bytes) {
    return play(samples, bytes, 2);
}
