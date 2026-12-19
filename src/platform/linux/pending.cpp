// TEMPORARY: what the Linux build does not have yet, as do-nothing stand-ins so the executable links and the game can
// boot. Each block goes as its part is ported:
//   renderer (null backend)      -> src/gpu/backend_common.cpp, vulkan.cpp, render_thread.cpp
//   input (no keys, no mouse)    -> src/core/input.cpp on SDL events
//   options rows and F10 panel   -> src/app/menu.cpp
//   splash, handover, focus      -> the SDL window
//   system link and voice        -> src/xdk/xnet.cpp on BSD sockets
#include <memory>
#include <string>

#include "app/app.h"
#include "core/input.h"
#include "gpu/backend.h"

// renderer: draws nothing, so the game runs on without a window
namespace gpu {

namespace {

class NullBackend final : public Backend {
public:
    bool Init(uint32_t, uint32_t) override { return true; }
    void Clear(const State&, uint32_t, const uint8_t*, uint32_t, uint32_t, float, uint32_t) override {}
    void Draw(const State&, uint32_t, uint32_t, uint32_t, const uint8_t*) override {}
    void Copy(const Surface&, const Surface&, uint32_t, uint32_t, uint32_t) override {}
    void Present(const Surface&, bool) override { app::Pace(); }
    void Sync(uint32_t, uint32_t) override {}
    void SyncLate(uint32_t) override {}
    void Flush() override {}
    void SetGamma(const uint8_t*) override {}
};

}  // namespace

std::unique_ptr<Backend> CreateBackend(app::Renderer) { return std::make_unique<NullBackend>(); }
std::unique_ptr<Backend> CreateThreadedBackend(std::unique_ptr<Backend> inner, app::Renderer) { return inner; }
void SavePipelineCache() {}

}  // namespace gpu

// input: the keyboard player is there with nothing held, no controllers
namespace input {

void Init(void*) {}
void StartControllers() {}
uint16_t HeldOnAnyController() { return 0; }
Pad Poll(int port) {
    Pad p;
    p.connected = port == KeyboardPort();
    return p;
}
int KeyboardPort() {
    const app::Settings& s = app::Get();
    for (int port = 0; port < 2; port++)
        if (s.players[port].keyboard) return port;
    return -1;
}
bool PadConnected(int) { return false; }
void Rumble(int, uint16_t, uint16_t) {}
void SetBlocked(bool) {}
void OnRawInput(void*) {}
void OnPress() {}
void OnClick() {}
void ReleaseCursor() {}
bool TakeMouse(float&, float&) { return false; }
void SetMenu(bool) {}
void SetPointer(bool) {}
bool Pointer() { return false; }
void SetTitleScreen(bool) {}
void SetPauseMenu(bool) {}
void SetOpsat(bool) {}
void SetMap(bool) {}
bool MapDrag() { return false; }
void SetQuickInventory(bool) {}
void SetTextEntry(bool) {}
void OnChar(unsigned) {}
std::u16string TakeChars() { return {}; }
void MovieFrame() {}
bool Movie() { return false; }
void SetView(View, float) {}
int TakeWheel() { return 0; }
int TakeKeypadButton() { return 0; }
int TakeMenuWheel() { return 0; }
void SetInteractionList(bool) {}
uint32_t StickKeys() { return 0; }
void SetNetSession(bool) {}
bool NetSession() { return false; }
void SetTrainingVideo(bool) {}
void SetInteractReloads(bool) {}
void SetTargeting(bool) {}
void SetAiming(bool) {}
bool Aiming() { return false; }
LookScale PadLookScale(bool) { return {1.0f, 1.0f}; }
float GameDeadZone() { return 0.0f; }
void SetCarrying(bool) {}
void SetHanging(bool) {}
void SetLadder(bool, bool) {}
void SetPipe(bool) {}
bool TakeEvent(KeyEvent) { return false; }
bool EventKeyHeld(KeyEvent) { return false; }
void SkipPromptShown() {}
void TapButtons(uint16_t, uint64_t) {}
void WaitForPress() {}
bool PressReleased() { return false; }
bool SkipKeyReleased() { return false; }
bool InMenu() { return false; }
bool KeyboardActive() { return false; }
bool Cursor(int&, int&, int&, int&) { return false; }
uint32_t Clicks() { return 0; }
bool Pressing() { return false; }
const Action* Actions(size_t* count) {
    *count = 0;
    return nullptr;
}
std::string Binding(size_t) { return {}; }
void Bind(size_t, int, int) {}
void Unbind(size_t) {}
bool TakeDeletePress() { return false; }
void ResetBindings() {}
void LoadBindings() {}
int PressedKey() { return 0; }
const Action* PadActions(size_t* count) {
    *count = 0;
    return nullptr;
}
std::string PadBinding(size_t) { return {}; }
void BindPad(size_t, int) {}
void ResetPadBindings() {}
int PressedPadButton() { return 0; }
bool ConsoleKey(int) { return false; }
bool HostKey(KeyEvent, int) { return false; }
bool ConsoleChar(unsigned) { return false; }

}  // namespace input

// options rows: none, and the F10 panel never opens
namespace app {

bool MenuOpen() { return false; }
uint32_t SettingsRevision() { return 0; }

namespace rows {
const Row* Page(int, size_t* count) {
    *count = 0;
    return nullptr;
}
std::string Value(const Row&) { return {}; }
void Step(const Row&, int) {}
void Defaults(int) {}
std::vector<std::string> Choices(const Row&, int* current) {
    *current = 0;
    return {};
}
void Choose(const Row&, int) {}
bool Shown(const Row&) { return false; }
bool Enabled(const Row&) { return false; }
}  // namespace rows

// no window to hold back or hand over, nor focus to lose
bool HandingOver() { return false; }
void FinishHandover() {}
void SplashFirstFrame() {}
void WaitWhileUnfocused() {}

}  // namespace app

// system link and voice: no network
namespace xnet {
bool SendVoiceLink(uint32_t, const void*, int) { return false; }
void SetCoopHost(bool (*)(uint32_t&, uint32_t&)) {}
bool CoopHostValues(uint32_t&, uint32_t&) { return false; }
}  // namespace xnet
