// The Linux entry point, in place of src/app/main.cpp. For now the game runs without a window: it boots into the
// title's own code, which goes on until it needs what is not ported yet (pending.cpp).
#include <pthread.h>
#include <signal.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <thread>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "image_symbols.h"
#include "kernel/kernel.h"
#include "platform/linux/platform.h"

namespace {

int g_argc = 0;
char** g_argv = nullptr;

std::mutex g_quit_lock;
std::condition_variable g_quit_cv;
bool g_quit = false;

bool HasArg(std::string_view arg) {
    for (int i = 1; i < g_argc; i++)
        if (arg == g_argv[i]) return true;
    return false;
}

// a fault on a guest thread: its registers and return addresses go to the log, as the crash dump filter does on
// Windows, then the default action (a core dump)
void OnFault(int sig, siginfo_t* info, void*) {
    if (kernel::Thread* t = kernel::Current(); t && t->ctx) {
        uint64_t va = uint64_t(reinterpret_cast<uintptr_t>(info->si_addr));
        uint64_t g = uint64_t(reinterpret_cast<uintptr_t>(kernel::g_base));
        LOGE("signal %d (%s) on guest thread %X at %llX, guest %08llX", sig, strsignal(sig), t->id,
             (unsigned long long)va, (unsigned long long)(va - g));
        kernel::LogGuestStack(*t->ctx, 256);
    }
    logx::Flush();
    signal(sig, SIG_DFL);
    raise(sig);
}

void CatchFaults() {
    struct sigaction sa{};
    sa.sa_sigaction = OnFault;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &sa, nullptr);
    // a send on a connection the peer closed fails with EPIPE, as Winsock's does, instead of ending the process
    signal(SIGPIPE, SIG_IGN);
}

// Ctrl+C and a terminating signal quit as the window's close button would. Blocked before any thread starts, so every
// thread inherits the mask and only this one takes them.
void WatchQuitSignals() {
    static sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
    std::thread([] {
        int sig = 0;
        sigwait(&set, &sig);
        LOGI("signal %d: quitting", sig);
        platform::RequestQuit();
    }).detach();
}

// the monitor's refresh rate, read again each second; 0 when unknown
uint32_t RefreshRate() {
    using clock = std::chrono::steady_clock;
    static uint32_t rate = 0;
    static clock::time_point next{};
    if (auto now = clock::now(); now >= next) {
        next = now + std::chrono::seconds(1);
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
        rate = mode && mode->refresh_rate > 1 ? uint32_t(mode->refresh_rate + 0.5f) : 0;
    }
    return rate;
}

}  // namespace

namespace platform {

void ErrorBox(const std::string& text) {
    LOGE("%s", text.c_str());
    logx::Flush();
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Splinter Cell: Double Agent", text.c_str(), nullptr);
}

void RequestQuit() {
    std::lock_guard lock(g_quit_lock);
    g_quit = true;
    g_quit_cv.notify_all();
}

const std::string& CommandLine() {
    static const std::string line = [] {
        std::string s;
        for (int i = 1; i < g_argc; i++) s += (i > 1 ? " " : "") + std::string(g_argv[i]);
        return s;
    }();
    return line;
}

}  // namespace platform

namespace app {

std::filesystem::path ExeDir() {
    static const std::filesystem::path dir = std::filesystem::canonical("/proc/self/exe").parent_path();
    return dir;
}

// --instance N: a second copy on this PC for system link tests
int Instance() {
    static const int n = [] {
        for (int i = 1; i + 1 < g_argc; i++)
            if (std::string_view(g_argv[i]) == "--instance") return std::max(0, std::min(8, std::atoi(g_argv[i + 1])));
        return 0;
    }();
    return n;
}

void* Window() { return nullptr; }

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

void ApplyDisplay() {}
void OpenGameWindow(bool) {}

void Pace() {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    uint32_t cap = Get().fps_cap;
    if (cap == kFpsCapRefresh) cap = RefreshRate();
    if (std::string_view(IMAGE_XBE) == "sc4_adv.xbe" && cap > kVersusMaxFps) cap = kVersusMaxFps;
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    // Linux sleeps to well under a millisecond: the last stretch spins less than on Windows
    while (clock::now() + std::chrono::microseconds(500) < next) std::this_thread::sleep_for(std::chrono::microseconds(250));
    while (clock::now() < next) std::this_thread::yield();
}

}  // namespace app

int main(int argc, char** argv) {
    g_argc = argc;
    g_argv = argv;
    CatchFaults();
    WatchQuitSignals();
    // one log a session: a relaunch (front end to mission, story to versus) carries on its predecessor's
    bool relaunched = HasArg("--relaunched");
    std::string log = app::Instance() > 1 ? "scda-" + std::to_string(app::Instance()) : "scda";
    logx::Init((app::ExeDir() / "logs").string(), log, relaunched);
    if (!SDL_Init(SDL_INIT_VIDEO)) LOGW("SDL video: %s", SDL_GetError());  // the monitors, and the window to come
    app::Load();
    if (relaunched && !logx::kVerbose) {
        LOGR("Relaunched: %s", std::filesystem::canonical("/proc/self/exe").filename().c_str());
    } else {
        app::LogSystem();
    }

    app::GameFiles game;
    if (!app::FindGame(game)) return 1;
    if (!app::PrepareGameCode(game)) return 1;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

    input::Init(app::Window());
    input::LoadBindings();
    std::string hdd = app::Instance() > 1 ? "hdd" + std::to_string(app::Instance()) : "hdd";
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), (app::ExeDir() / hdd).string())) {
        platform::ErrorBox("The game failed to start, see the log in the logs folder.");
        return 1;
    }

    {
        std::unique_lock lock(g_quit_lock);
        g_quit_cv.wait(lock, [] { return g_quit; });
    }
    gpu::SavePipelineCache();
    logx::Flush();
    kernel::Shutdown(0);
}
