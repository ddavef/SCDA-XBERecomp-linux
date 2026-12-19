#pragma once
// What the shared sources call on Linux in place of a Win32 call they make on Windows
#include <functional>
#include <string>

union SDL_Event;

namespace platform {

// a message box over the game, or on its own before the window is up; returns once dismissed
void ErrorBox(const std::string& text);
// the window's close button: the game shuts down as from WM_CLOSE on Windows
void RequestQuit();
bool QuitRequested();  // a close, Ctrl+C or a terminating signal came: a first start build stops
// the arguments after the executable's path, space separated, as GetCommandLineW has them after it on Windows
const std::string& CommandLine();
// fn on the main thread, which owns the window, returning once it has run there
void OnMainThread(std::function<void()> fn);
// the compositor's token for the next instance's window to take the keyboard from this one (Wayland's
// xdg-activation), empty without one; any thread (handover.cpp)
std::string ActivationToken();
// main thread (input_events.cpp): the keyboard layout and text input once the window is up, then each SDL event
void StartInput();
void HandleInputEvent(const SDL_Event& e);
// main thread (splash.cpp): an event of a window other than the game's, the boot splash's
void SplashEvent(const SDL_Event& e);

// Feral GameMode (gamemode.cpp), asked for while app::Settings::gamemode is on: Missing without GameMode installed,
// Launcher when gamemoderun started the game with it on already, Failed when the daemon did not take this process
enum class GameMode { Off, On, Missing, Launcher, Failed };
void StartGameMode();  // once at launch, after the settings load
GameMode GameModeState();  // any thread

}  // namespace platform
