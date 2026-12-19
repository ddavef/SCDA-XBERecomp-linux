// The relaunch handover on Linux, in place of src/app/handover.cpp. The previous instance (kernel::Relaunch) keeps its
// window up until this one has shown its first frames: this one writes to the pipe it was given (--handover=fd), and
// the previous one goes. A Wayland window only shows once it has presented, so this window opens as it always does and
// the old one is under it until then. The previous instance asks the compositor for an activation token
// (xdg-activation-v1) so this window takes the keyboard from it.
#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>

#include <SDL3/SDL.h>
#include <wayland-client.h>

#include "app/app.h"
#include "core/log.h"
#include "platform/linux/platform.h"
#include "xdg-activation-v1-client-protocol.h"

namespace {

int g_ready = -1;
std::atomic<bool> g_handing{false};

// main thread: on a queue of its own, so SDL's events are left to SDL
std::string RequestToken() {
    std::string token;
    auto* w = static_cast<SDL_Window*>(app::Window());
    const char* driver = SDL_GetCurrentVideoDriver();
    if (!w || !driver || std::strcmp(driver, "wayland") != 0) return token;
    SDL_PropertiesID props = SDL_GetWindowProperties(w);
    auto* display = static_cast<wl_display*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
    auto* surface = static_cast<wl_surface*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
    if (!display || !surface) return token;
    wl_event_queue* queue = wl_display_create_queue(display);
    auto* wrapped = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapped), queue);
    wl_registry* registry = wl_display_get_registry(wrapped);
    xdg_activation_v1* activation = nullptr;
    static const wl_registry_listener kRegistry = {
        [](void* data, wl_registry* r, uint32_t name, const char* interface, uint32_t) {
            if (std::strcmp(interface, xdg_activation_v1_interface.name) == 0)
                *static_cast<xdg_activation_v1**>(data) =
                    static_cast<xdg_activation_v1*>(wl_registry_bind(r, name, &xdg_activation_v1_interface, 1));
        },
        [](void*, wl_registry*, uint32_t) {},
    };
    wl_registry_add_listener(registry, &kRegistry, &activation);
    wl_display_roundtrip_queue(display, queue);
    if (activation) {
        bool done = false;
        struct Result {
            std::string* token;
            bool* done;
        } result{&token, &done};
        static const xdg_activation_token_v1_listener kToken = {
            [](void* data, xdg_activation_token_v1*, const char* t) {
                auto* r = static_cast<Result*>(data);
                *r->token = t ? t : "";
                *r->done = true;
            },
        };
        xdg_activation_token_v1* request = xdg_activation_v1_get_activation_token(activation);
        xdg_activation_token_v1_add_listener(request, &kToken, &result);
        xdg_activation_token_v1_set_surface(request, surface);  // the window asking: this one, which has the keyboard
        xdg_activation_token_v1_commit(request);
        while (!done && wl_display_dispatch_queue(display, queue) >= 0) {
        }
        xdg_activation_token_v1_destroy(request);
        xdg_activation_v1_destroy(activation);
    }
    wl_registry_destroy(registry);
    wl_proxy_wrapper_destroy(wrapped);
    wl_event_queue_destroy(queue);
    return token;
}

}  // namespace

namespace platform {

std::string ActivationToken() {
    std::string token;
    OnMainThread([&] { token = RequestToken(); });
    LOGI("relaunch: activation token %s", token.empty() ? "none" : "taken");
    return token;
}

}  // namespace platform

namespace app {

bool StartHandover() {
    const std::string& line = platform::CommandLine();
    if (size_t at = line.find("--handover="); at != std::string::npos) g_ready = std::atoi(line.c_str() + at + 11);
    if (g_ready < 0 || fcntl(g_ready, F_SETFD, FD_CLOEXEC) != 0) {
        g_ready = -1;
        return false;
    }
    g_handing = true;
    LOGI("handover: the previous instance waits for the first frames");
    return true;
}

bool HandingOver() { return g_handing; }

void FinishHandover() {
    if (!g_handing.exchange(false)) return;
    char ready = 1;
    if (write(g_ready, &ready, 1) != 1) LOGW("handover: the previous instance was not told (%s)", std::strerror(errno));
    close(g_ready);
    g_ready = -1;
}

}  // namespace app
