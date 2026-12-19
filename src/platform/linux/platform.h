#pragma once
// What the shared sources call on Linux in place of a Win32 call they make on Windows
#include <string>

namespace platform {

// a message box over the game, or on its own before the window is up; returns once dismissed
void ErrorBox(const std::string& text);
// the window's close button: the game shuts down as from WM_CLOSE on Windows
void RequestQuit();
// the arguments after the executable's path, space separated, as GetCommandLineW has them after it on Windows
const std::string& CommandLine();

}  // namespace platform
