// Mixer output through an SDL audio stream, in place of the SDK's audio/xaudio2.cpp: the same steps, queue and downmix;
// the stream converts to whatever the device (PipeWire, PulseAudio) takes, and moves on with the default device
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <optional>
#include <ratio>
#include <thread>

#include "audio/audio.h"
#include "audio/downmix.h"
#include "audio/sub_filter.h"
#include "core/log.h"

namespace audio {

namespace {

constexpr uint32_t kFrames = 32;  // a step, the console's own: what the title changes is heard from the next one on
using Steps = std::chrono::duration<int64_t, std::ratio<kFrames, kRate>>;
constexpr int64_t kSecond = kRate / kFrames;  // in steps
constexpr int64_t k10Ms = kSecond / 100;
constexpr uint32_t kSub = 3;  // its channel in the mix

std::atomic<bool> g_surround{false};
std::atomic<bool> g_mono{false};
std::atomic<uint32_t> g_mode{kOutputAuto};
std::atomic<bool> g_mode_changed{false};
std::atomic<bool> g_paused{false};

struct Output {
    SDL_AudioStream* stream = nullptr;
    uint32_t channels = 2;       // fed to the stream
    int64_t period = 2 * k10Ms;  // steps the device takes at once
};

const char* OutputName() {
    if (g_mono) return "mono";
    return g_surround ? "5.1" : "stereo";
}

// What the stream is fed: the 5.1 mix as it is on a device with 5.1 speakers (SDL's 6 channel order is the mixer's),
// else its downmix
void Apply(Output& out) {
    SDL_AudioSpec device{};
    int frames = 0;
    if (!SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device, &frames)) device.channels = 2;
    if (device.freq > 0 && frames > 0) out.period = int64_t(frames) * kSecond / device.freq + 1;
    uint32_t mode = g_mode;
    g_surround = mode == kOutputAuto ? device.channels >= 6 : mode == kOutputSurround;
    g_mono = mode == kOutputMono;
    // a 5.1 mix on a device without 5.1 speakers is mixed down as well
    out.channels = g_surround && device.channels >= 6 ? kChannels : 2;
    SDL_AudioSpec spec{SDL_AUDIO_F32, int(out.channels), int(kRate)};
    SDL_SetAudioStreamFormat(out.stream, &spec, nullptr);
    LOGR("audio: %s output, %d device channels, %d ms at once", OutputName(), device.channels,
         int(out.period * 1000 / kSecond));
}

std::optional<Output> Open() {
    static bool ready = false;
    if (!ready) ready = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!ready) return std::nullopt;
    Output out;
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, int(kRate)};
    out.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!out.stream) return std::nullopt;
    Apply(out);
    return out;
}

// with no device the mix still runs at its rate, so the title's sounds play out and end: a second of it, between tries
// to open one
void RenderUnheard(const std::function<void(float*, uint32_t)>& render) {
    float mix[kFrames * kChannels];
    auto start = std::chrono::steady_clock::now();
    for (int64_t done = 0; done < kSecond;) {
        auto due = std::chrono::steady_clock::now() - start;
        for (; done < kSecond && Steps(done) < due; done++) render(mix, kFrames);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

void Pump(Output& out, const std::function<void(float*, uint32_t)>& render) {
    using Clock = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    constexpr int64_t kMostAhead = 10 * k10Ms;
    constexpr auto kSettle = std::chrono::minutes(2);
    float mix[kFrames * kChannels];
    float front[kFrames * 2];
    SubFilter sub_filter;
    int64_t queued = 0;  // steps in the stream, as last seen or added to
    auto step = [&] {
        g_queue_ms = uint32_t(queued * 1000 / kSecond);
        render(mix, kFrames);
        bool downmix = out.channels != kChannels;
        for (uint32_t i = 0; i < kFrames; i++) {
            float* speakers = &mix[i * kChannels];
            speakers[kSub] = CutAtFullScale(sub_filter.Run(speakers[kSub]));
            if (!downmix) continue;
            FrontPair pair = Downmix(speakers, g_mono);
            front[i * 2] = pair.left;
            front[i * 2 + 1] = pair.right;
        }
        SDL_PutAudioStreamData(out.stream, downmix ? front : mix, int(kFrames * out.channels * sizeof(float)));
        queued++;
    };
    auto waiting = [&] {
        return SDL_GetAudioStreamQueued(out.stream) / int64_t(kFrames * out.channels * sizeof(float));
    };
    int64_t ahead = k10Ms;  // steps left in the stream once the device took its share
    int64_t least = ahead;  // fewest that were left since the last change
    auto play = [&] {
        for (queued = waiting(); queued < ahead + out.period;) step();
        SDL_ResumeAudioStreamDevice(out.stream);
    };
    play();
    Clock::time_point last_pass = Clock::now();
    Clock::time_point changed = last_pass;
    bool stopped = false;
    bool full = false;  // the device grabs the first steps in one go, that isn't running dry
    for (;;) {
        if (g_mode_changed.exchange(false)) Apply(out);
        if (g_paused != stopped) {
            stopped = !stopped;
            full = false;
            if (stopped) SDL_PauseAudioStreamDevice(out.stream);
            else play();
        }
        if (stopped) {
            std::this_thread::sleep_for(milliseconds(10));
            last_pass = Clock::now();
            continue;
        }
        int64_t left = waiting();
        if (left < queued) {
            last_pass = Clock::now();
            least = std::min(least, left);
        }
        queued = left;
        if (queued >= ahead) full = true;
        bool ran_dry = full && !queued;
        if (ran_dry) {
            g_starved++;
            full = false;
        }
        // a starved stream crackles: queue 10 ms more each time, drop what went unused for a while
        bool starved = ran_dry && ahead < kMostAhead;
        if (starved) {
            ahead += k10Ms;
            LOGR("audio: output starved, queueing %d ms", int(ahead * 1000 / kSecond));
        }
        if (starved || last_pass - changed > kSettle) {
            if (!starved && least) ahead -= (least - 1) / k10Ms * k10Ms;
            least = ahead;
            changed = last_pass;
        }
        // the stream refills at the rate it plays, so the title's changes are heard in even steps
        int64_t since = std::chrono::duration_cast<Steps>(Clock::now() - last_pass).count();
        if (queued < std::min(ahead + since, kMostAhead + out.period)) step();
        else std::this_thread::sleep_for(milliseconds(1));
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
        std::optional<Output> out = Open();
        if (!out) LOGE("audio: %s, no sound", SDL_GetError());
        opened.set_value();
        while (!out) {
            RenderUnheard(render);
            out = Open();
        }
        Pump(*out, render);
    }).detach();
    known.wait();
}

}  // namespace audio
