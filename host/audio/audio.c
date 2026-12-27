#include <SDL3/SDL.h>

enum { VOICES = 4, RATE = 48000, MAX_FRAMES = 3 * RATE, MAX_QUEUED = 10 * RATE, STEREO = 4 };

static struct {
    SDL_AudioDeviceID device;
    // One stream per cue, then one for finished blocks. SDL's audio thread pulls from them all.
    SDL_AudioStream *streams[VOICES + 1];
} output;

void audio_close(void) {
    if (!output.device) return;
    SDL_CloseAudioDevice(output.device);
    for (int i = 0; i <= VOICES; ++i)
        if (output.streams[i]) SDL_DestroyAudioStream(output.streams[i]);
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
    // SDL mixes the streams. Cues leave half the range free even at full overlap.
    // Finished blocks already have their gain.
    for (int i = 0; i <= VOICES; ++i) {
        output.streams[i] = SDL_CreateAudioStream(&pcm, NULL);
        if (!output.streams[i] ||
            !SDL_SetAudioStreamGain(output.streams[i], i < VOICES ? 0.5f / VOICES : 1.0f))
            goto fail;
    }
    if (SDL_BindAudioStreams(output.device, output.streams, VOICES + 1)) return true;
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
        SDL_AudioStream *voice = output.streams[i];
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

Sint64 audio_queued(void) {
    if (!output.device) return -1;
    const int bytes = SDL_GetAudioStreamQueued(output.streams[VOICES]);
    return bytes < 0 ? -1 : bytes / STEREO;
}

bool audio_queue(const Uint8 *block, size_t bytes) {
    const Sint64 queued = audio_queued();
    if (queued < 0 || !block || !bytes || bytes % STEREO ||
        bytes / STEREO > (size_t)(MAX_QUEUED - queued))
        return false;
    return SDL_PutAudioStreamData(output.streams[VOICES], block, (int)bytes);
}
