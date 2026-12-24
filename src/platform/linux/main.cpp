// The Linux entry point and the game window, in place of src/app/main.cpp. The main thread owns the SDL window and
// runs its events; the window calls other threads make (the renderer's surface, a display change) come to it through
// SDL_RunOnMainThread, as they come through the window's message queue on Windows.
#include <pthread.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "image_symbols.h"
#include "kernel/kernel.h"
#include "platform/linux/platform.h"
#include "xdk/sound_capture.h"

namespace {

constexpr const char* kTitle = "Tom Clancy's Splinter Cell: Double Agent";

int g_argc = 0;
char** g_argv = nullptr;
SDL_Window* g_window = nullptr;
std::atomic<bool> g_quit{false};

bool HasArg(std::string_view arg) {
    for (int i = 1; i < g_argc; i++)
        if (arg == g_argv[i]) return true;
    return false;
}

// The process a terminal or launcher started stays until the game quits, however many times it relaunches: a relaunch
// starts the next instance beside the current one and the current one goes (kernel::Relaunch), so this process forks
// the game and, as child subreaper, takes each next instance as its own child. It exits with the last one's code.
// Ctrl+C reaches the game through the terminal's process group; a SIGTERM or SIGHUP sent to this process alone (a
// launcher's stop) is passed on to the instance running.
volatile sig_atomic_t g_forward = 0;

void Forward(int sig) {
    std::FILE* f = std::fopen(("/proc/self/task/" + std::to_string(getpid()) + "/children").c_str(), "r");
    if (!f) return;
    for (int pid; std::fscanf(f, "%d", &pid) == 1;) kill(pid, sig);
    std::fclose(f);
}

// the game's exit code once it has quit, or -1 in the forked game, which carries on
int Supervise() {
    prctl(PR_SET_CHILD_SUBREAPER, 1);
    pid_t game = fork();
    if (game < 0) return -1;  // no supervisor then: the game runs in this process
    if (game == 0) return -1;
    struct sigaction sa{};
    sa.sa_handler = [](int sig) { g_forward = sig; };  // no SA_RESTART: waitpid returns to pass it on
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
    signal(SIGINT, SIG_IGN);
    int code = 0;
    for (;;) {
        int status = 0;
        pid_t done = waitpid(-1, &status, 0);
        if (done > 0) code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        else if (errno == ECHILD) break;
        if (int sig = g_forward) {
            g_forward = 0;
            Forward(sig);
        }
    }
    return code;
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

// Ctrl+C and a terminating signal quit as the window's close button does. Blocked before any thread starts, so every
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

// the window's monitor's refresh rate, read again each second; 0 when unknown
uint32_t RefreshRate() {
    using clock = std::chrono::steady_clock;
    static uint32_t rate = 0;
    static clock::time_point next{};
    if (auto now = clock::now(); now >= next) {
        next = now + std::chrono::seconds(1);
        SDL_DisplayID d = g_window ? SDL_GetDisplayForWindow(g_window) : 0;
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(d ? d : SDL_GetPrimaryDisplay());
        rate = mode && mode->refresh_rate > 1 ? uint32_t(mode->refresh_rate + 0.5f) : 0;
    }
    return rate;
}

// main thread: the settings' monitor, display mode and size. Borderless is the desktop's own mode; Fullscreen the
// mode nearest the setting's size, which a Wayland compositor emulates by scaling; Windowed the output's size.
void ApplyNow() {
    const app::Settings& s = app::Get();
    std::string monitor;
    {
        std::lock_guard lock(app::UiLock());
        monitor = s.monitor;
    }
    auto display = SDL_DisplayID(reinterpret_cast<uintptr_t>(app::MonitorHandle(monitor)));
    app::Mode out = app::Output();
    int at = int(SDL_WINDOWPOS_CENTERED_DISPLAY(display));
    if (s.display_mode == app::DisplayMode::Windowed) {
        float scale = std::max(SDL_GetDisplayContentScale(display), 1.0f);
        SDL_SetWindowFullscreen(g_window, false);
        SDL_SetWindowSize(g_window, int(out.width / scale), int(out.height / scale));
        SDL_SetWindowPosition(g_window, at, at);
    } else {
        SDL_SetWindowPosition(g_window, at, at);  // onto the monitor first, so it goes full screen there
        SDL_DisplayMode mode{};
        bool change = s.display_mode == app::DisplayMode::Fullscreen && s.width && s.height &&
                      SDL_GetClosestFullscreenDisplayMode(display, int(s.width), int(s.height), 0.0f, true, &mode);
        SDL_SetWindowFullscreenMode(g_window, change ? &mode : nullptr);
        SDL_SetWindowFullscreen(g_window, true);
    }
    SDL_SyncWindow(g_window);
    app::g_display_applied++;
}

// the window's events, until the game quits; the calls other threads hand the main thread run in SDL_WaitEvent
void RunEvents() {
    while (!g_quit) {
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 100)) continue;
        do {
            // the boot splash's own, kept from the game's input and focus
            if (SDL_Window* from = SDL_GetWindowFromEvent(&e); from && from != g_window) {
                platform::SplashEvent(e);
                continue;
            }
            {
                std::lock_guard lock(app::UiLock());
                if (ImGui::GetCurrentContext()) ImGui_ImplSDL3_ProcessEvent(&e);
            }
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) platform::RequestQuit();
            platform::HandleInputEvent(e);
        } while (SDL_PollEvent(&e));
    }
}

}  // namespace

namespace platform {

void ErrorBox(const std::string& text) {
    LOGE("%s", text.c_str());
    logx::Flush();
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Splinter Cell: Double Agent", text.c_str(), g_window);
}

void RequestQuit() {
    g_quit = true;
    SDL_Event e{};
    e.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&e);  // wakes the main thread's wait
}

bool QuitRequested() { return g_quit; }

const std::string& CommandLine() {
    static const std::string line = [] {
        std::string s;
        for (int i = 1; i < g_argc; i++) s += (i > 1 ? " " : "") + std::string(g_argv[i]);
        return s;
    }();
    return line;
}

void OnMainThread(std::function<void()> fn) {
    if (SDL_IsMainThread()) return fn();
    SDL_RunOnMainThread([](void* p) { (*static_cast<std::function<void()>*>(p))(); }, &fn, true);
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

void* Window() { return g_window; }

std::recursive_mutex& UiLock() {
    static std::recursive_mutex m;
    return m;
}

// any thread; returns at once, as the message Windows posts
void ApplyDisplay() {
    SDL_RunOnMainThread([](void*) { ApplyNow(); }, nullptr, false);
}
// after the boot splash (splash.cpp). The splash goes once the window has asked for the keyboard: on Wayland the
// request is granted as the splash's, which has it, where Windows closes the splash first
void OpenGameWindow(bool apply) {
    platform::OnMainThread([apply] {
        if (apply) ApplyNow();
        SDL_ShowWindow(g_window);
        SDL_RaiseWindow(g_window);
        CloseSplash();
    });
}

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
    // before any thread: a relaunched instance is the supervisor's already
    if (!HasArg("--relaunched"))
        if (int code = Supervise(); code >= 0) return code;
    CatchFaults();
    WatchQuitSignals();
    // one log a session: a relaunch (front end to mission, story to versus) carries on its predecessor's
    bool relaunched = HasArg("--relaunched");
    std::string log = app::Instance() > 1 ? "scda-" + std::to_string(app::Instance()) : "scda";
    logx::Init((app::ExeDir() / "logs").string(), log, relaunched);
    // closing the boot splash, the only window shown then, leaves the game booting as on Windows; the game window's
    // close quits on its own (RunEvents)
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    if (!SDL_Init(SDL_INIT_VIDEO)) LOGE("SDL video: %s", SDL_GetError());
    app::Load();
    if (relaunched && !logx::kVerbose) {
        LOGR("Relaunched: %s", std::filesystem::canonical("/proc/self/exe").filename().c_str());
    } else {
        app::LogSystem();
    }
    platform::StartGameMode();

    app::GameFiles game;
    if (!app::FindGame(game)) return 1;
    if (!app::PrepareGameCode(game)) return 1;

    bool splash = app::OpenSplash();
    std::string title = app::Instance() ? std::string(kTitle) + " [" + std::to_string(app::Instance()) + "]" : kTitle;
    g_window = SDL_CreateWindow(title.c_str(), 1280, 720,
                                SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_RESIZABLE |
                                    SDL_WINDOW_HIDDEN);
    if (!g_window) {
        platform::ErrorBox(std::string("The game window could not be opened: ") + SDL_GetError());
        return 1;
    }
    // relaunched: the previous instance's window stays up under this one until its first frames (handover.cpp)
    app::StartHandover();
    // behind a splash the window stays hidden until the game's first frame (app::OpenGameWindow)
    if (!splash) {
        ApplyNow();
        SDL_ShowWindow(g_window);
        SDL_RaiseWindow(g_window);  // asks the compositor for the keyboard (Wayland's xdg-activation)
    }
    LOGI("window: %s, video driver %s", app::Get().display_mode == app::DisplayMode::Windowed ? "windowed" : "full screen",
         SDL_GetCurrentVideoDriver());

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplSDL3_InitForVulkan(g_window);

    input::Init(app::Window());
    input::LoadBindings();
    platform::StartInput();
    std::string hdd = app::Instance() > 1 ? "hdd" + std::to_string(app::Instance()) : "hdd";
    if (!kernel::Boot(std::move(game.xbe), IMAGE_XBE, game.dir.string(), (app::ExeDir() / hdd).string())) {
        platform::ErrorBox("The game failed to start, see the log in the logs folder.");
        return 1;
    }

    RunEvents();
    if (dsound::g_capture) dsound::g_toggle_capture();
    gpu::SavePipelineCache();
    logx::Flush();
    kernel::Shutdown(0);
}
