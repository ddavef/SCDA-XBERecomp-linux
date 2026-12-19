// The boot splash on Linux, in place of src/app/splash.cpp and by its rules: SplinterCell4Logo.bmp or .png beside the
// executable, in a borderless window at one image pixel per screen pixel, while the game boots behind it with its
// window hidden and waits at its first frame until the splash has been up kMinimum. No file, or a relaunch into a
// mission: no splash. Centred on the game's monitor where a window may place itself (X11); a Wayland compositor
// places it as it places any window. Its alpha shows the desktop through where the compositor blends windows.
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "gpu/texturedumper.h"
#include "platform/linux/platform.h"

namespace app {

namespace {

constexpr auto kMinimum = std::chrono::seconds(1);
constexpr const char* kFiles[] = {"SplinterCell4Logo.bmp", "SplinterCell4Logo.png"};

SDL_Window* g_splash = nullptr;
SDL_Renderer* g_renderer = nullptr;
SDL_Texture* g_picture = nullptr;
SDL_Cursor* g_wait = nullptr;
std::atomic<bool> g_waiting{false};
std::chrono::steady_clock::time_point g_until;

// over transparent black, so the window's pixels come out premultiplied as compositors blend them
void Draw() {
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 0);
    SDL_RenderClear(g_renderer);
    SDL_RenderTexture(g_renderer, g_picture, nullptr, nullptr);
    SDL_RenderPresent(g_renderer);
}

// main thread: the picture as a texture of the splash window's renderer
bool Upload(const gpu::texturedumper::Image& img) {
    g_renderer = SDL_CreateRenderer(g_splash, nullptr);
    SDL_Surface* s = g_renderer ? SDL_CreateSurfaceFrom(int(img.width), int(img.height), SDL_PIXELFORMAT_BGRA32,
                                                        const_cast<uint8_t*>(img.levels[0].px.data()),
                                                        int(img.width * 4))
                                : nullptr;
    g_picture = s ? SDL_CreateTextureFromSurface(g_renderer, s) : nullptr;
    SDL_DestroySurface(s);
    return g_picture;
}

}  // namespace

bool OpenSplash() {
    if (platform::CommandLine().find("--relaunched") != std::string::npos) return false;
    gpu::texturedumper::Image img;
    std::filesystem::path path;
    for (const char* name : kFiles) {
        std::error_code ec;
        path = ExeDir() / name;
        if (!std::filesystem::exists(path, ec)) continue;
        if (gpu::texturedumper::ReadImage(path, img)) break;
        LOGW("splash: %s could not be read", path.c_str());
    }
    if (img.levels.empty()) return false;

    // one image pixel per screen pixel: the window's size in the display's logical units
    auto display = SDL_DisplayID(reinterpret_cast<uintptr_t>(MonitorHandle(Get().monitor)));
    float scale = SDL_GetDisplayContentScale(display);
    if (scale <= 0) scale = 1;
    g_splash = SDL_CreateWindow("Tom Clancy's Splinter Cell: Double Agent", std::max(1, int(img.width / scale + 0.5f)),
                                std::max(1, int(img.height / scale + 0.5f)),
                                SDL_WINDOW_BORDERLESS | SDL_WINDOW_TRANSPARENT | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                    SDL_WINDOW_HIDDEN);
    if (!g_splash || !Upload(img)) {
        LOGW("splash: no window (%s)", SDL_GetError());
        CloseSplash();
        return false;
    }
    int at = int(SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    SDL_SetWindowPosition(g_splash, at, at);
    SDL_ShowWindow(g_splash);
    Draw();
    g_wait = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAIT);
    if (g_wait) SDL_SetCursor(g_wait);
    g_until = std::chrono::steady_clock::now() + kMinimum;
    g_waiting = true;
    LOGI("splash: %s, %ux%u", path.c_str(), img.width, img.height);
    return true;
}

void SplashFirstFrame() {
    if (!g_waiting.exchange(false)) return;
    std::this_thread::sleep_until(g_until);
    OpenGameWindow();
}

void CloseSplash() {
    if (g_picture) SDL_DestroyTexture(g_picture);
    if (g_renderer) SDL_DestroyRenderer(g_renderer);
    if (g_splash) SDL_DestroyWindow(g_splash);
    g_picture = nullptr;
    g_renderer = nullptr;
    g_splash = nullptr;
    if (g_wait) {
        SDL_SetCursor(SDL_GetDefaultCursor());
        SDL_DestroyCursor(g_wait);
        g_wait = nullptr;
    }
}

}  // namespace app

namespace platform {

void SplashEvent(const SDL_Event& e) {
    if (!app::g_splash || SDL_GetWindowFromEvent(&e) != app::g_splash) return;
    if (e.type == SDL_EVENT_WINDOW_EXPOSED) app::Draw();
    // closed on its own (Alt+F4): the game window still opens at the first frame
    if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) app::CloseSplash();
}

}  // namespace platform
