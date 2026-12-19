// The monitors, from SDL, in place of the Win32 ones in src/app/settings.cpp. A display's device name is SDL's for it
// (its connector, DP-1, on Wayland); the monitor setting keeps that name.
#include <algorithm>

#include <SDL3/SDL.h>

#include "app/app.h"

namespace app {

namespace {

// the display the window is on, else the primary one
SDL_DisplayID CurrentDisplay() {
    if (auto* w = static_cast<SDL_Window*>(Window()))
        if (SDL_DisplayID d = SDL_GetDisplayForWindow(w)) return d;
    return SDL_GetPrimaryDisplay();
}

}  // namespace

Mode Desktop() {
    if (const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(CurrentDisplay()))
        return {uint32_t(m->w * m->pixel_density + 0.5f), uint32_t(m->h * m->pixel_density + 0.5f)};
    return {1920, 1080};
}

std::vector<Display> Displays() {
    std::vector<Display> out;
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    for (int i = 0; i < count; i++) {
        const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(ids[i]);
        const char* name = SDL_GetDisplayName(ids[i]);
        if (!m) continue;
        out.push_back({name ? name : "", i + 1,
                       {uint32_t(m->w * m->pixel_density + 0.5f), uint32_t(m->h * m->pixel_density + 0.5f)},
                       ids[i] == primary});
    }
    SDL_free(ids);
    return out;
}

// the SDL_DisplayID, as a pointer in place of an HMONITOR
void* MonitorHandle(const std::string& device) {
    int count = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    SDL_DisplayID found = 0;
    for (int i = 0; i < count && !device.empty(); i++)
        if (const char* name = SDL_GetDisplayName(ids[i]); name && device == name) found = ids[i];
    SDL_free(ids);
    return reinterpret_cast<void*>(uintptr_t(found ? found : SDL_GetPrimaryDisplay()));
}

}  // namespace app
