// The game code on Linux, in place of src/app/game_code.cpp, which it follows step for step: keep them in step. A
// release carries none of the game's code: xbe_recomp translates each xbe in assets to C++, the system's clang
// compiles that and links it with lld into <exe>.so beside the executables, from the compiler folder (xbe_recomp,
// the configs, the headers and each executable's list of overrides). The first start does this behind a progress
// window. Finished objects are kept, so a closed window or a crash loses only the files in progress.
//
// The compiler is the release's own, LLVM's clang and ld.lld in the compiler folder, as on Windows: the Steam Linux
// Runtime's container cannot see the system's. Without them (a build of this tree) it is the system's, whose updates
// do not rebuild the game code: its objects meet the executable at the C level only.
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <toml++/toml.hpp>

#include "app/app.h"
#include "app/panel_colors.h"
#include "core/input.h"
#include "core/log.h"
#include "image_symbols.h"
#include "kernel/disc.h"
#include "platform/linux/platform.h"

extern char** environ;

namespace dispatch {
bool Load(const std::filesystem::path& so);  // cpu/dispatch.cpp
}  // namespace dispatch

namespace app {

namespace {

namespace fs = std::filesystem;

// the executables and the xbe recompiled into each
struct Image {
    const char* exe;
    const char* xbe;
    const char* config;
};
constexpr Image kImages[] = {
    {"SCDA", "default.xbe", "scda_v2.toml"},
    {"SCDA_Versus", "sc4_adv.xbe", "sc4_adv.toml"},
};

// as CMakePresets.json and CMakeLists.txt compile and link it
constexpr const char* kClangFlags[] = {"-std=c++20", "-O2", "-march=x86-64-v2", "-fPIC", "-fno-strict-aliasing",
                                       "-DNDEBUG", "-DX86_GAME_CODE", "-nostdinc", "-nostdinc++", "-w"};
constexpr const char* kTitle = "Tom Clancy's Splinter Cell: Double Agent - XBE Recomp";
constexpr uint64_t kJobMemory = 512ull << 20;  // a compiler's peak on the biggest file is about half of this
constexpr uint64_t kDiskNeeded = 1ull << 30;    // both images' sources, objects and libraries, with room to spare
// XInput's buttons, as input::HeldOnAnyController reports them
constexpr uint16_t kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000;

enum class Stage { Translating, Compiling, Linking, Ready };

// written by the build thread, read by the window
struct Progress {
    std::atomic<Stage> stage{Stage::Translating};
    std::atomic<uint64_t> bytes_done{0};
    std::atomic<uint64_t> bytes_total{0};
    std::atomic<uint32_t> files_done{0};
    std::atomic<uint32_t> files_total{0};
    std::atomic<uint32_t> first_wave{1};  // files compiled before the time left is worth showing
    std::atomic<int64_t> compile_start{0};  // steady clock ms
    std::atomic<bool> cancel{false};
};

Progress g_progress;
std::string g_failure;  // the step that failed, written by the build thread before it ends
bool g_delete_compiler = false;  // ticked on the ready page
uint64_t g_compiler_bytes = 0;
fs::path g_clang, g_lld;

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

fs::path CompilerDir() { return ExeDir() / "compiler"; }
fs::path WorkDir(const Image& image) { return CompilerDir() / "work" / image.exe; }
fs::path CodeSo(const Image& image) { return ExeDir() / (std::string(image.exe) + ".so"); }
fs::path StampFile(const Image& image) { return WorkDir(image) / "built.txt"; }
fs::path CompileLog() { return ExeDir() / "logs" / "compile.log"; }

// keeps the failed step for the message the player sees; false, to return
bool RecordFailure(const std::string& what) {
    g_failure = what;
    LOGE("Game code: %s", what.c_str());
    return false;
}

// a program on the PATH, empty when there is none
fs::path FindTool(const char* name) {
    const char* path = std::getenv("PATH");
    for (std::string_view rest = path ? path : "/usr/bin"; !rest.empty();) {
        size_t colon = rest.find(':');
        fs::path candidate = fs::path(std::string(rest.substr(0, colon))) / name;
        if (access(candidate.c_str(), X_OK) == 0) return candidate;
        rest = colon == std::string_view::npos ? std::string_view() : rest.substr(colon + 1);
    }
    return {};
}

// an image to build, with what its finished library is stamped with
struct Target {
    const Image* image = nullptr;
    std::vector<uint8_t> xbe;
    std::string stamp;
};

// a library serves the executable it was linked against and the xbe it was translated from
bool StampFor(const Image& image, const std::vector<uint8_t>& xbe, std::string& stamp) {
    struct stat st{};
    if (stat((ExeDir() / image.exe).c_str(), &st) != 0) return false;
    uint64_t time = uint64_t(st.st_mtim.tv_sec) * 1000000000ull + uint64_t(st.st_mtim.tv_nsec);
    stamp = std::to_string(st.st_size) + " " + std::to_string(time) + " " + Sha1(xbe);
    return true;
}

// a library the CMake build linked has no stamp: it is current when newer than the executable
bool Current(const Target& target) {
    std::error_code ec;
    fs::file_time_type built = fs::last_write_time(CodeSo(*target.image), ec);
    if (ec) return false;
    std::ifstream f(StampFile(*target.image));
    if (!f) return built > fs::last_write_time(ExeDir() / target.image->exe, ec);
    std::string line;
    return std::getline(f, line) && line == target.stamp;
}

// an image's xbe from the game in assets: the extracted file, else the mounted disc image
bool ReadXbe(const GameFiles& game, const char* name, std::vector<uint8_t>& out) {
    if (std::string_view(name) == IMAGE_XBE) {
        out = game.xbe;
        return true;
    }
    std::ifstream f(game.dir / name, std::ios::binary);
    if (f) {
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }
    const kernel::Disc* disc = kernel::MountedDisc();
    return disc && disc->Load(name, out);
}

std::vector<Target> StaleTargets(const GameFiles& game) {
    std::vector<Target> stale;
    for (const Image& image : kImages) {
        Target target{&image};
        if (!ReadXbe(game, image.xbe, target.xbe)) {
            LOGW("game code: no %s in the game files, %s is not built", image.xbe, image.exe);
            continue;
        }
        if (!StampFor(image, target.xbe, target.stamp) || Current(target)) continue;
        stale.push_back(std::move(target));
    }
    return stale;
}

// a source to compile and the object it makes
struct Job {
    fs::path source;
    fs::path object;
    uint64_t bytes = 0;
};

uint32_t PartitionCount(const Image& image) {
    try {
        toml::table t = toml::parse_file((CompilerDir() / "config" / image.config).string());
        return uint32_t(t["xbe"]["partitions"].value_or(int64_t(0)));
    } catch (const toml::parse_error&) {
        return 0;
    }
}

// the newest of what every object of an image is built from besides its own source
fs::file_time_type SharedInputsTime(const Image& image) {
    std::error_code ec;
    fs::file_time_type newest = fs::last_write_time(WorkDir(image) / "x86_recomp_shared.h", ec);
    for (auto& e : fs::recursive_directory_iterator(CompilerDir() / "include", ec))
        newest = std::max(newest, e.last_write_time(ec));
    return newest;
}

// the image's sources whose object is missing or older than what it is built from
void AddJobs(const Image& image, std::vector<Job>& jobs) {
    fs::path work = WorkDir(image);
    std::vector<std::string> names{"x86_func_mapping"};
    for (uint32_t i = 0; i < PartitionCount(image); i++) names.push_back("x86_recomp." + std::to_string(i));
    fs::file_time_type shared = SharedInputsTime(image);
    for (const std::string& name : names) {
        Job job{work / (name + ".cpp"), work / (name + ".o")};
        std::error_code ec;
        job.bytes = fs::file_size(job.source, ec);
        fs::file_time_type built = fs::last_write_time(job.object, ec);
        if (!ec && built > shared && built > fs::last_write_time(job.source, ec)) continue;
        jobs.push_back(std::move(job));
    }
}

// compilers that run at once: one a logical processor, as many as the free memory holds
size_t Slots() {
    uint64_t available = 0;
    std::ifstream meminfo("/proc/meminfo");
    for (std::string key; meminfo >> key;) {
        uint64_t kb = 0;
        meminfo >> kb;
        if (key == "MemAvailable:") available = kb * 1024;
        meminfo.ignore(64, '\n');
    }
    size_t by_memory = size_t(available / kJobMemory);
    size_t by_cpu = std::max(1u, std::thread::hardware_concurrency());
    return std::clamp<size_t>(std::min(by_memory, by_cpu), 1, 64);
}

// starts and waits on the build's processes: each in a group of its own, so the terminal's Ctrl+C reaches the game,
// which stops the build, rather than the compilers; their output goes to logs/compile.log
class Processes {
public:
    Processes() {
        std::error_code ec;
        fs::create_directories(CompileLog().parent_path(), ec);
        log_ = open(CompileLog().c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    }
    ~Processes() {
        Cancel();
        if (log_ >= 0) close(log_);
    }

    // 0 when it did not start
    pid_t Start(const std::vector<std::string>& args) {
        std::vector<char*> argv;
        for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
        if (log_ >= 0) {
            posix_spawn_file_actions_adddup2(&files, log_, 1);
            posix_spawn_file_actions_adddup2(&files, log_, 2);
        }
        posix_spawnattr_t attr;
        posix_spawnattr_init(&attr);
        sigset_t none;
        sigemptyset(&none);
        posix_spawnattr_setsigmask(&attr, &none);  // the game blocks its quit signals for one thread to take them
        posix_spawnattr_setpgroup(&attr, 0);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETPGROUP);
        pid_t pid = 0;
        int err = posix_spawn(&pid, argv[0], &files, &attr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&files);
        posix_spawnattr_destroy(&attr);
        if (err) {
            LOGE("game code: could not start %s (%s)", argv[0], std::strerror(err));
            return 0;
        }
        setpriority(PRIO_PROCESS, id_t(pid), 10);  // below the desktop, as below normal on Windows
        running_.push_back(pid);
        return pid;
    }

    // reaps a process that ended: false while it runs; ok, whether it exited cleanly
    bool Ended(pid_t pid, bool& ok) {
        int status = 0;
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == 0) return false;
        ok = done == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
        std::erase(running_, pid);
        return true;
    }

    // all of them, polled; false when cancelled, which ends every process of the build
    bool WaitAll(const std::vector<pid_t>& pids, std::vector<bool>& ok) {
        ok.assign(pids.size(), false);
        std::vector<bool> ended(pids.size(), false);
        for (size_t left = pids.size(); left;) {
            for (size_t i = 0; i < pids.size(); i++) {
                bool clean = false;
                if (ended[i] || !Ended(pids[i], clean)) continue;
                ended[i] = true;
                ok[i] = clean;
                left--;
            }
            if (Cancelled()) return Cancel();
            if (left) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return true;
    }

    bool Cancel() {
        for (pid_t pid : running_) kill(pid, SIGKILL);
        for (pid_t pid : running_) waitpid(pid, nullptr, 0);
        running_.clear();
        return false;
    }

    static bool Cancelled() { return g_progress.cancel || platform::QuitRequested(); }

private:
    int log_ = -1;
    std::vector<pid_t> running_;
};

// xbe_recomp writes each image's C++ into its work folder, the images side by side
bool Translate(std::vector<Target>& targets, Processes& run) {
    std::vector<pid_t> pids;
    for (Target& target : targets) {
        fs::path work = WorkDir(*target.image);
        fs::path xbe = work / target.image->xbe;
        std::ofstream(xbe, std::ios::binary).write(reinterpret_cast<const char*>(target.xbe.data()), target.xbe.size());
        fs::path config = CompilerDir() / "config" / target.image->config;
        pid_t pid = run.Start({(CompilerDir() / "xbe_recomp").string(), config.string(), xbe.string(), work.string()});
        if (!pid) return RecordFailure("xbe_recomp could not be started.");
        pids.push_back(pid);
    }
    std::vector<bool> ok;
    if (!run.WaitAll(pids, ok)) return false;
    bool all = true;
    for (size_t i = 0; i < pids.size(); i++)
        if (!ok[i]) all = RecordFailure(std::string("Translating ") + targets[i].image->xbe + " failed.");
    return all;
}

// clang finds its lld by this path, the release's beside it or the system's
std::string LinkerFlag() { return "--ld-path=" + g_lld.string(); }

std::vector<std::string> CompileCommand(const Job& job) {
    fs::path include = CompilerDir() / "include";
    std::vector<std::string> args{g_clang.string()};
    args.insert(args.end(), std::begin(kClangFlags), std::end(kClangFlags));
    args.insert(args.end(), {std::string("-isystem"), (include / "freestanding").string(), "-I" + include.string(),
                             std::string("-c"), job.source.string(), std::string("-o"), job.object.string() + ".tmp"});
    return args;
}

// an object is written beside its final name and moved there once whole
bool FinishJob(const Job& job, bool ok) {
    std::string name = job.source.parent_path().filename().string() + "/" + job.source.filename().string();
    if (!ok) return RecordFailure("Compiling " + name + " failed.");
    fs::path temp = job.object;
    temp += ".tmp";
    std::error_code ec;
    fs::rename(temp, job.object, ec);
    if (ec) return RecordFailure("Saving the compiled " + name + " failed.");
    g_progress.bytes_done += job.bytes;
    g_progress.files_done++;
    return true;
}

// the biggest files first, as many at once as Slots allows
bool Compile(std::vector<Job>& jobs, Processes& run) {
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.bytes > b.bytes; });
    size_t slots = Slots();
    LOGR("Game code: compiling %zu files, %zu at a time, with %s", jobs.size(), slots, g_clang.c_str());
    for (const Job& job : jobs) g_progress.bytes_total += job.bytes;
    g_progress.files_total = uint32_t(jobs.size());
    g_progress.first_wave = uint32_t(std::min(slots, jobs.size()));
    g_progress.compile_start = NowMs();
    g_progress.stage = Stage::Compiling;

    std::vector<std::pair<pid_t, const Job*>> running;
    size_t next = 0;
    while (next < jobs.size() || !running.empty()) {
        for (; running.size() < slots && next < jobs.size(); next++) {
            pid_t pid = run.Start(CompileCommand(jobs[next]));
            if (!pid) {
                RecordFailure("clang++ could not be started.");
                return run.Cancel();
            }
            running.emplace_back(pid, &jobs[next]);
        }
        bool any = false;
        for (size_t i = 0; i < running.size();) {
            bool ok = false;
            if (!run.Ended(running[i].first, ok)) {
                i++;
                continue;
            }
            any = true;
            if (!FinishJob(*running[i].second, ok)) return run.Cancel();
            running.erase(running.begin() + ptrdiff_t(i));
        }
        if (Processes::Cancelled()) return run.Cancel();
        if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return true;
}

// lld links the objects into the library, the functions the executable overrides left to it as it loads, then the
// stamp says what it was built from
bool Link(const Target& target, Processes& run) {
    const Image& image = *target.image;
    fs::path work = WorkDir(image);
    fs::path overrides = CompilerDir() / (std::string(image.exe) + ".overrides");
    std::string so = CodeSo(image).filename().string();
    std::vector<std::string> args{g_clang.string(), "-shared", "-fuse-ld=lld", LinkerFlag(), "-nostdlib",
                                  "-Wl,--dynamic-list=" + overrides.string(), "-Wl,-soname," + so, "-o",
                                  CodeSo(image).string(), (work / "x86_func_mapping.o").string()};
    for (uint32_t i = 0; i < PartitionCount(image); i++) args.push_back((work / ("x86_recomp." + std::to_string(i) + ".o")).string());
    pid_t pid = run.Start(args);
    if (!pid) return RecordFailure("clang++ could not be started to link.");
    std::vector<bool> ok;
    if (!run.WaitAll({pid}, ok)) return false;
    if (!ok[0]) return RecordFailure("Linking " + so + " failed.");
    std::ofstream(StampFile(image)) << target.stamp << "\n";
    return true;
}

bool Build(std::vector<Target>& targets) {
    Processes run;
    if (!Translate(targets, run)) return false;
    std::vector<Job> jobs;
    for (const Target& target : targets) AddJobs(*target.image, jobs);
    if (!Compile(jobs, run)) return false;
    g_progress.stage = Stage::Linking;
    for (const Target& target : targets)
        if (!Link(target, run)) return false;
    return true;
}

// what stops a build before it starts, for the player to fix; empty when nothing does
std::string Blocker(const std::vector<Target>& targets) {
    std::error_code ec;
    g_clang = CompilerDir() / "clang";
    g_lld = CompilerDir() / "ld.lld";
    if (access(g_clang.c_str(), X_OK) != 0 || access(g_lld.c_str(), X_OK) != 0) {
        g_clang = FindTool("clang++");
        g_lld = FindTool("ld.lld");
    }
    if (g_clang.empty() || g_lld.empty())
        return "Preparing the game needs clang and lld, which build its code for this PC, and the compiler folder has "
               "none. Extract the whole release again, or install them from your distribution's packages (named "
               "clang and lld on Arch, Debian, Ubuntu and Fedora), then start the game again.";
    if (!fs::exists(CompilerDir() / "xbe_recomp", ec))
        return "The compiler folder is missing files. Extract the whole release again, then start the game.";
    for (const Target& target : targets) {
        if (!fs::exists(CompilerDir() / (std::string(target.image->exe) + ".overrides"), ec))
            return "The compiler folder is missing files. Extract the whole release again, then start the game.";
        fs::create_directories(WorkDir(*target.image), ec);
        if (ec) return "The game's folder cannot be written to. Move it somewhere you can write to, such as your home.";
    }
    struct statvfs fs_info{};
    if (statvfs(CompilerDir().c_str(), &fs_info) == 0 && uint64_t(fs_info.f_bavail) * fs_info.f_frsize < kDiskNeeded)
        return "Preparing the game needs 1 GB of free space on the drive it is on.";
    return {};
}

std::string StageText() {
    switch (g_progress.stage.load()) {
        case Stage::Translating:
            return "Translating the game's code";
        case Stage::Compiling:
            return "Compiling the game's code, file " +
                   std::to_string(std::min(g_progress.files_done + 1, g_progress.files_total.load())) + " of " +
                   std::to_string(g_progress.files_total);
        case Stage::Linking:
            return "Linking the game's code";
        default:
            return "Start the game now?";
    }
}

// from the rate the files compiled so far went at, once every compiler has finished one
std::string TimeLeftText() {
    if (g_progress.stage != Stage::Compiling) return {};
    uint64_t done = g_progress.bytes_done;
    if (g_progress.files_done < g_progress.first_wave || !done) return "Working out the time left";
    double elapsed = double(NowMs() - g_progress.compile_start);
    double left = elapsed * double(g_progress.bytes_total - done) / double(done);
    int minutes = int(left / 60000.0 + 0.5);
    if (minutes < 1) return "Less than a minute left";
    return "About " + std::to_string(minutes) + (minutes == 1 ? " minute left" : " minutes left");
}

float Fraction() {
    switch (g_progress.stage.load()) {
        case Stage::Translating:
            return 0.0f;
        case Stage::Compiling:
            return g_progress.bytes_total ? float(g_progress.bytes_done) / float(g_progress.bytes_total) : 0.0f;
        default:
            return 1.0f;
    }
}

// what the compiler folder holds, shown beside the delete box
uint64_t CompilerBytes() {
    uint64_t bytes = 0;
    std::error_code ec;
    for (auto& e : fs::recursive_directory_iterator(CompilerDir(), ec))
        if (e.is_regular_file(ec)) bytes += e.file_size(ec);
    return bytes;
}

// the game runs from the libraries alone; a later release brings the compiler folder again
void DeleteCompiler() {
    std::error_code ec;
    fs::remove_all(CompilerDir(), ec);
    if (ec) LOGE("Game code: deleting the compiler folder failed: %s", ec.message().c_str());
    else LOGR("Game code: compiler folder deleted");
}

bool AskStop(SDL_Window* w) {
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes"},
    };
    SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, w, kTitle,
                           "Stop preparing the game? What is done so far is kept, and the next start carries on.",
                           2, buttons, nullptr};
    int pressed = 0;
    return SDL_ShowMessageBox(&box, &pressed) && pressed == 1;
}

// the page, as the Windows window lays it out: a heading, the stage, the bar, then the percentage and the time left,
// or the choices once ready. Returns 1 to start, 0 to leave, -1 to stay.
int DrawPage(bool pad) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##prepare", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    bool ready = g_progress.stage == Stage::Ready;
    ImGui::TextUnformatted(ready ? "The game is ready." : "Preparing the game for this PC. This only happens once.");
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::TextUnformatted(StageText().c_str());
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kHeading);
    ImGui::ProgressBar(Fraction(), ImVec2(-1, 0), "");
    ImGui::PopStyleColor();
    int choice = -1;
    if (!ready) {
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::Text("%d%%", int(Fraction() * 100.0f));
        std::string left = TimeLeftText();
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(left.c_str()).x - ImGui::GetStyle().WindowPadding.x);
        ImGui::TextUnformatted(left.c_str());
        ImGui::PopStyleColor();
    } else {
        std::string toggle = "Delete the compiler files, " + std::to_string(g_compiler_bytes >> 20) + " MB" +
                             (pad ? " (X)" : "");
        ImGui::Checkbox(toggle.c_str(), &g_delete_compiler);
        const char* start = pad ? "Start (A)" : "Start";
        const char* exit = pad ? "Exit (B)" : "Exit";
        float width = ImGui::CalcTextSize("Start (A)").x + ImGui::GetStyle().FramePadding.x * 4;
        ImGui::SameLine(ImGui::GetWindowWidth() - width * 2 - ImGui::GetStyle().ItemSpacing.x -
                        ImGui::GetStyle().WindowPadding.x);
        if (ImGui::Button(start, ImVec2(width, 0))) choice = 1;
        ImGui::SameLine();
        if (ImGui::Button(exit, ImVec2(width, 0))) choice = 0;
    }
    ImGui::End();
    return choice;
}

// the last lines of logs/compile.log, where a compiler's error is
std::string CompileLogTail() {
    constexpr size_t kTailBytes = 1500;
    std::ifstream f(CompileLog(), std::ios::binary | std::ios::ate);
    if (!f) return {};
    std::streamoff size = f.tellg();
    std::streamoff start = size > std::streamoff(kTailBytes) ? size - std::streamoff(kTailBytes) : 0;
    std::string tail(size_t(size - start), '\0');
    f.seekg(start);
    f.read(tail.data(), std::streamsize(tail.size()));
    if (start) tail.erase(0, tail.find('\n') + 1);  // from a whole line
    return tail;
}

void ShowFailure() {
    std::string text = "Preparing the game failed. " + g_failure;
    if (std::string tail = CompileLogTail(); !tail.empty()) text += "\n\nThe last lines of the log:\n\n" + tail;
    text += "\n\nThe full details are in logs/compile.log.";
    platform::ErrorBox(text);
}

// the build on its own thread, the window on this one; false when it failed, the player stopped it, or chose Exit
bool BuildWithWindow(std::vector<Target>& targets) {
    if (std::string blocker = Blocker(targets); !blocker.empty()) {
        platform::ErrorBox(blocker);
        return false;
    }
    input::StartControllers();
    SDL_Window* w = SDL_CreateWindow(kTitle, 560, 150, SDL_WINDOW_HIGH_PIXEL_DENSITY);
    SDL_Renderer* r = w ? SDL_CreateRenderer(w, nullptr) : nullptr;
    if (!r) {
        LOGW("game code: no progress window (%s), building without one", SDL_GetError());
        bool ok = Build(targets);
        if (!ok && !Processes::Cancelled()) ShowFailure();
        if (w) SDL_DestroyWindow(w);
        return ok;
    }
    SDL_SetRenderVSync(r, 1);
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGuiContext* ui = ImGui::CreateContext();
    ImGui::SetCurrentContext(ui);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.FontGlobalScale = std::max(1.0f, SDL_GetWindowDisplayScale(w)) * 1.15f;
    for (auto [col, colour] : kPanelColors) ImGui::GetStyle().Colors[col] = colour;
    ImGui::GetStyle().WindowBorderSize = 0;
    ImGui_ImplSDL3_InitForSDLRenderer(w, r);
    ImGui_ImplSDLRenderer3_Init(r);

    std::atomic<bool> ok{false}, done{false};
    std::thread worker([&] {
        ok = Build(targets);
        if (ok) g_progress.stage = Stage::Ready;
        done = true;
    });
    bool start = false, open = true, counted = false;
    uint16_t held = 0;
    while (open) {
        for (SDL_Event e; SDL_PollEvent(&e);) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            bool ready = g_progress.stage == Stage::Ready;
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) input::OnPadAdded(e.gdevice.which);
            else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) input::OnPadRemoved(e.gdevice.which);
            else if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (ready) open = false;
                else if (AskStop(w)) g_progress.cancel = true;
            } else if (e.type == SDL_EVENT_KEY_DOWN && ready && !e.key.repeat) {
                // once ready: Enter starts the game, Escape leaves, Space ticks the delete box
                if (e.key.scancode == SDL_SCANCODE_SPACE) g_delete_compiler = !g_delete_compiler;
                else if (e.key.scancode == SDL_SCANCODE_RETURN) start = true, open = false;
                else if (e.key.scancode == SDL_SCANCODE_ESCAPE) open = false;
            }
        }
        // failed or stopped: the window goes; ready stays up for the player's pick
        if (done && !ok) open = false;
        if (done && ok && !counted) {
            g_compiler_bytes = CompilerBytes();
            counted = true;
            SDL_FlashWindow(w, SDL_FLASH_UNTIL_FOCUSED);
        }
        // a controller's A starts, B leaves and X ticks the delete box, once ready; on the press, not the hold
        uint16_t now = input::HeldOnAnyController(), pressed = uint16_t(now & ~held);
        held = now;
        bool pad = false;
        for (int slot = 0; slot < 4 && !pad; slot++) pad = input::PadConnected(slot);
        if (g_progress.stage == Stage::Ready) {
            if (pressed & kPadX) g_delete_compiler = !g_delete_compiler;
            if (pressed & kPadA) start = true, open = false;
            else if (pressed & kPadB) open = false;
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (int choice = DrawPage(pad); choice >= 0) start = choice == 1, open = false;
        ImGui::Render();
        const ImVec4& bg = kPanelBg;
        SDL_SetRenderDrawColorFloat(r, bg.x, bg.y, bg.z, 1.0f);
        SDL_RenderClear(r);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), r);
        SDL_RenderPresent(r);
    }
    if (!done) g_progress.cancel = true;  // the window went first: the build stops
    worker.join();
    if (ok && g_delete_compiler) DeleteCompiler();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext(ui);
    ImGui::SetCurrentContext(previous);
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(w);
    if (!ok && !Processes::Cancelled()) ShowFailure();
    return ok && start;
}

}  // namespace

bool PrepareGameCode(const GameFiles& game) {
    // one build at a time: a second copy of the game started meanwhile waits for it, then finds the library current
    std::error_code ec;
    int lock = -1;
    if (fs::exists(CompilerDir(), ec) && fs::create_directories(CompilerDir() / "work", ec), !ec)
        lock = open((CompilerDir() / "work" / ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock >= 0) flock(lock, LOCK_EX);
    std::vector<Target> stale = StaleTargets(game);
    for (const Target& target : stale) LOGR("Game code: building %s.so", target.image->exe);
    bool built = stale.empty() || BuildWithWindow(stale);
    if (lock >= 0) close(lock);
    if (!built) return false;
    for (const Image& image : kImages)
        if (std::string_view(image.xbe) == IMAGE_XBE && dispatch::Load(CodeSo(image))) return true;
    platform::ErrorBox("The game's code could not be loaded, see the log in the logs folder.");
    return false;
}

}  // namespace app
