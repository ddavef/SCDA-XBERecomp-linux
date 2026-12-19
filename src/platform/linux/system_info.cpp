// The release log's opening lines on Linux, in place of src/app/system_info.cpp: what the game runs on and with which
// settings
#include <cpuid.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>

#include "app/app.h"
#include "build_info.h"
#include "core/log.h"
#include "image_symbols.h"

namespace app {

namespace {

// the distribution's name (/etc/os-release) and the kernel's release
std::string OsVersion() {
    std::string name = "Linux";
    std::ifstream f("/etc/os-release");
    for (std::string line; std::getline(f, line);) {
        if (line.rfind("PRETTY_NAME=", 0) != 0) continue;
        name = line.substr(12);
        if (name.size() >= 2 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
        break;
    }
    if (utsname u{}; uname(&u) == 0) name += std::string(" (kernel ") + u.release + ")";
    // a desktop session names its display server
    if (const char* session = std::getenv("XDG_SESSION_TYPE")) name += std::string(", ") + session;
    return name;
}

std::string CpuName() {
    unsigned r[4] = {};
    if (!__get_cpuid(0x80000000, &r[0], &r[1], &r[2], &r[3]) || r[0] < 0x80000004) return "unknown";
    char brand[49] = {};
    for (unsigned i = 0; i < 3; i++) {
        __get_cpuid(0x80000002 + i, &r[0], &r[1], &r[2], &r[3]);
        std::memcpy(brand + i * 16, r, 16);
    }
    std::string s = brand;
    s.erase(0, s.find_first_not_of(' '));
    s.erase(s.find_last_not_of(' ') + 1);
    return s;
}

}  // namespace

void LogSystem() {
    std::time_t now = std::time(nullptr);
    char date[32] = {};
    std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    // Debug builds name their commit
    constexpr const char* kBuild = logx::kVerbose ? " (" SCDA_COMMIT ", debug)" : "";
    LOGR("Splinter Cell: Double Agent XBE Recomp V%d%s, %s (%s), %s", kVersion, kBuild,
         std::filesystem::canonical("/proc/self/exe").filename().c_str(), IMAGE_XBE, date);
    LOGR("Path: %s", ExeDir().c_str());
    LOGR("OS: %s", OsVersion().c_str());
    LOGR("CPU: %s (%u threads)", CpuName().c_str(), std::thread::hardware_concurrency());
    double ram = double(sysconf(_SC_PHYS_PAGES)) * double(sysconf(_SC_PAGE_SIZE));
    LOGR("RAM: %.1f GB", ram / 1073741824.0);
    Mode desk = Desktop();
    LOGR("Desktop: %ux%u", desk.width, desk.height);
    LogSettings();
}

}  // namespace app
