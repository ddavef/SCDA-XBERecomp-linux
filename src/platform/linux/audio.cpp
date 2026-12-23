// Mixer output through an SDL audio stream, in place of the SDK's audio/xaudio2.cpp: 10 ms buffers, a queue that
// grows when it runs dry, and the same fold to stereo; the stream converts to whatever the device (PipeWire,
// PulseAudio) takes
#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

#include "audio/audio.h"
#include "core/log.h"

namespace audio {

namespace {

// channel order of the frames the mixer renders
enum Speaker : uint32_t { FrontLeft, FrontRight, Centre, Sub, BackLeft, BackRight };

// the console's stereo downmix in the DOLBY image: centre and back pair at -3 dB, no sub
constexpr float kCentreFold = 0.707f;
constexpr float kBackFold = 0.707f;

std::atomic<bool> g_surround{false};
std::atomic<bool> g_mono{false};
std::atomic<uint32_t> g_mode{kOutputAuto};
std::atomic<bool> g_mode_changed{false};
std::atomic<bool> g_paused{false};

int DeviceChannels() {
    SDL_AudioSpec spec{};
    int frames = 0;
    return SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &frames) ? spec.channels : 2;
}

// What the stream is fed: the 5.1 mix as it is on a device with 5.1 speakers (SDL's 6 channel order is the mixer's),
// else folded to the front pair. Returns the channels fed.
uint32_t Apply(SDL_AudioStream* s) {
    int device = DeviceChannels();
    uint32_t mode = g_mode;
    g_surround = mode == kOutputAuto ? device >= 6 : mode == kOutputSurround;
    g_mono = mode == kOutputMono;
    // a 5.1 mix on a device without 5.1 speakers is folded to stereo
    uint32_t channels = g_surround && device >= 6 ? kChannels : 2;
    SDL_AudioSpec spec{SDL_AUDIO_F32, int(channels), int(kRate)};
    SDL_SetAudioStreamFormat(s, &spec, nullptr);
    LOGI("audio: %s output, %d device channels", g_mono ? "mono" : g_surround ? "5.1" : "stereo", device);
    return channels;
}

// L = FL + kCentreFold C + kBackFold BL and R = FR + kCentreFold C + kBackFold BR without the sub; mono hears the
// average of the two, as the console's mono downmix
void Fold(const float* in, float* out, uint32_t frames, bool mono) {
    for (uint32_t i = 0; i < frames; i++, in += kChannels, out += 2) {
        float l = in[FrontLeft] + kCentreFold * in[Centre] + kBackFold * in[BackLeft];
        float r = in[FrontRight] + kCentreFold * in[Centre] + kBackFold * in[BackRight];
        if (mono) l = r = (l + r) * 0.5f;
        out[0] = l;
        out[1] = r;
    }
}

void Pump(SDL_AudioStream* s, uint32_t channels, const std::function<void(float*, uint32_t)>& render) {
    using std::chrono::milliseconds;
    constexpr uint32_t kFrames = kRate / 100;
    constexpr uint32_t kMinQueued = 3;
    constexpr uint32_t kMaxQueued = 10;
    std::vector<float> mix(kFrames * kChannels), folded(kFrames * 2);
    uint32_t depth = kMinQueued;
    bool stopped = false;
    SDL_ResumeAudioStreamDevice(s);
    for (uint32_t n = 0;;) {
        if (g_mode_changed.exchange(false)) channels = Apply(s);
        if (g_paused != stopped) {
            stopped = !stopped;
            if (stopped) SDL_PauseAudioStreamDevice(s);
            else SDL_ResumeAudioStreamDevice(s);
        }
        if (stopped) {
            std::this_thread::sleep_for(milliseconds(10));
            continue;
        }
        int chunk = int(kFrames * channels * sizeof(float));
        int queued = SDL_GetAudioStreamQueued(s);
        // a starved stream crackles: queue one buffer more each time, up to kMaxQueued
        if (n && queued <= 0 && depth < kMaxQueued) {
            depth++;
            LOGI("audio: output starved, queueing %u ms", depth * 10);
        }
        if (queued >= int(depth) * chunk) {
            std::this_thread::sleep_for(milliseconds(2));
            continue;
        }
        render(mix.data(), kFrames);
        const float* out = mix.data();
        if (channels != kChannels) {
            Fold(mix.data(), folded.data(), kFrames, g_mono);
            out = folded.data();
        }
        SDL_PutAudioStreamData(s, out, chunk);
        n++;
    }
}

}  // namespace

bool IsSurround() { return g_surround; }

bool IsMono() { return g_mono; }

void SetOutputMode(uint32_t mode) {
    if (g_mode.exchange(mode) != mode) g_mode_changed = true;
}

void SetPaused(bool paused) { g_paused = paused; }

void StartOutput(std::function<void(float*, uint32_t)> render) {
    std::promise<void> opened;
    std::future<void> known = opened.get_future();
    std::thread([render, opened = std::move(opened)]() mutable {
        SDL_AudioStream* s = nullptr;
        uint32_t channels = 2;
        if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            SDL_AudioSpec spec{SDL_AUDIO_F32, 2, int(kRate)};
            s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            if (s) channels = Apply(s);
        }
        opened.set_value();
        if (!s) {
            LOGE("audio: %s, no sound", SDL_GetError());
            return;
        }
        Pump(s, channels, render);
    }).detach();
    known.wait();
}

}  // namespace audio
