// Feral GameMode on Linux: with the GAMEMODE setting on, this instance asks GameMode's daemon for what the system's
// gamemode.ini has (the CPU governor, the process's priorities, the GPU's performance level), through GameMode's own
// client library, loaded at run time as GameMode's gamemode_client.h does: without GameMode installed the setting
// says so and does nothing. A launcher that runs the game under gamemoderun (Lutris, a Steam launch option) has had
// GameMode on for it since before main, its preloaded library having asked for the process it started (the
// supervisor, src/platform/linux/main.cpp, which the game is forked from) and for each relaunched instance: that is
// left as it is. Each instance asks for itself as it starts; the daemon drops the one a relaunch ends.
#include <dlfcn.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "app/app.h"
#include "core/log.h"
#include "platform/linux/platform.h"

namespace platform {

namespace {

constexpr auto kPoll = std::chrono::milliseconds(250);  // how soon a change of the setting is acted on

// libgamemode's entry points, as gamemode_client.h binds them; query is missing before GameMode 1.3
struct Client {
    int (*start)() = nullptr;
    int (*end)() = nullptr;
    int (*query)() = nullptr;
    const char* (*error)() = nullptr;
};

template <typename F>
void Bind(void* lib, const char* name, F& fn) {
    fn = reinterpret_cast<F>(dlsym(lib, name));
}

Client LoadClient() {
    Client c;
    void* lib = dlopen("libgamemode.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return c;
    Bind(lib, "real_gamemode_request_start", c.start);
    Bind(lib, "real_gamemode_request_end", c.end);
    Bind(lib, "real_gamemode_query_status", c.query);
    Bind(lib, "real_gamemode_error_string", c.error);
    if (!c.start || !c.end || !c.error) return Client{};
    return c;
}

std::atomic<GameMode> g_state{GameMode::Off};

// gamemoderun preloads libgamemodeauto into what it starts; status 2: this process is GameMode's client already
bool ByLauncher(const Client& c) {
    const char* preload = std::getenv("LD_PRELOAD");
    if (preload && std::strstr(preload, "libgamemodeauto")) return true;
    return c.query && c.query() == 2;
}

void Run() {
    Client c = LoadClient();
    if (!c.start) {
        g_state = GameMode::Missing;
        LOGR("GameMode: not installed (no libgamemode.so.0)");
        return;
    }
    if (ByLauncher(c)) {
        g_state = GameMode::Launcher;
        LOGR("GameMode: on, the launcher's (gamemoderun)");
        return;
    }
    bool asked = false;       // the setting as last acted on
    bool registered = false;  // the daemon took this process
    for (;; std::this_thread::sleep_for(kPoll)) {
        bool want = app::Get().gamemode;
        if (want == asked) continue;
        asked = want;
        if (want) {
            registered = c.start() >= 0;
            g_state = registered ? GameMode::On : GameMode::Failed;
            if (registered) LOGR("GameMode: on");
            else LOGE("GameMode: not started: %s", c.error());
        } else {
            if (registered && c.end() < 0) LOGE("GameMode: not ended: %s", c.error());
            else if (registered) LOGR("GameMode: off");
            registered = false;
            g_state = GameMode::Off;
        }
    }
}

}  // namespace

void StartGameMode() { std::thread(Run).detach(); }

GameMode GameModeState() { return g_state; }

}  // namespace platform
