// The game code, <exe>.so beside the executable, in place of src/app/game_code.cpp. For now the build makes it from
// the xbe in assets; building it from the player's game at first start, as a Windows release does, comes later.
#include <filesystem>

#include "app/app.h"
#include "core/log.h"
#include "platform/linux/platform.h"

namespace dispatch {
bool Load(const std::filesystem::path& so);  // cpu/dispatch.cpp
}  // namespace dispatch

namespace app {

bool PrepareGameCode(const GameFiles&) {
    namespace fs = std::filesystem;
    fs::path exe = fs::canonical("/proc/self/exe");
    fs::path so = exe.parent_path() / (exe.filename().string() + ".so");
    std::error_code ec;
    if (!fs::exists(so, ec)) {
        platform::ErrorBox("The game's code, " + so.filename().string() + ", is missing beside " +
                           exe.filename().string() + ". Build it with the " + exe.filename().string() +
                           "_code target.");
        return false;
    }
    if (dispatch::Load(so)) return true;
    platform::ErrorBox("The game's code could not be loaded, see the log in the logs folder.");
    return false;
}

}  // namespace app
