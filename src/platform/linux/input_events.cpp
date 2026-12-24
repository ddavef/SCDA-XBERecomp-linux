// The window's keyboard and mouse on Linux: the Win32 input calls src/core/input.cpp makes (win32_input.h), and SDL's
// events handed on to it as the window procedure in src/app/main.cpp hands Windows' messages on.
//
// A key is a Windows virtual-key code. Letters are the layout's (the AZERTY A key is VK 'A', as Windows numbers it),
// every other key its US position's code, and a key the layout moves off a letter takes a code a letter left free,
// so no two keys share one. The same table answers MapVirtualKeyExW, so a bind (a US position) finds the key the
// layout has there, and its label the layout's character, as on Windows.
#include "platform/linux/win32_input.h"

#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <iterator>
#include <thread>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"
#include "platform/linux/platform.h"
#include "xdk/sound_capture.h"

namespace {

// the keys that move with the layout: SDL's scan code, the US set 1 scan code input.cpp's positions name, the key
struct Position {
    SDL_Scancode sc;
    UINT scan;
    int vk;
};
constexpr Position kPositions[] = {
    {SDL_SCANCODE_1, 0x02, '1'}, {SDL_SCANCODE_2, 0x03, '2'}, {SDL_SCANCODE_3, 0x04, '3'},
    {SDL_SCANCODE_4, 0x05, '4'}, {SDL_SCANCODE_5, 0x06, '5'}, {SDL_SCANCODE_6, 0x07, '6'},
    {SDL_SCANCODE_7, 0x08, '7'}, {SDL_SCANCODE_8, 0x09, '8'}, {SDL_SCANCODE_9, 0x0A, '9'},
    {SDL_SCANCODE_0, 0x0B, '0'}, {SDL_SCANCODE_MINUS, 0x0C, VK_OEM_MINUS}, {SDL_SCANCODE_EQUALS, 0x0D, VK_OEM_PLUS},
    {SDL_SCANCODE_Q, 0x10, 'Q'}, {SDL_SCANCODE_W, 0x11, 'W'}, {SDL_SCANCODE_E, 0x12, 'E'},
    {SDL_SCANCODE_R, 0x13, 'R'}, {SDL_SCANCODE_T, 0x14, 'T'}, {SDL_SCANCODE_Y, 0x15, 'Y'},
    {SDL_SCANCODE_U, 0x16, 'U'}, {SDL_SCANCODE_I, 0x17, 'I'}, {SDL_SCANCODE_O, 0x18, 'O'},
    {SDL_SCANCODE_P, 0x19, 'P'}, {SDL_SCANCODE_LEFTBRACKET, 0x1A, VK_OEM_4}, {SDL_SCANCODE_RIGHTBRACKET, 0x1B, VK_OEM_6},
    {SDL_SCANCODE_A, 0x1E, 'A'}, {SDL_SCANCODE_S, 0x1F, 'S'}, {SDL_SCANCODE_D, 0x20, 'D'},
    {SDL_SCANCODE_F, 0x21, 'F'}, {SDL_SCANCODE_G, 0x22, 'G'}, {SDL_SCANCODE_H, 0x23, 'H'},
    {SDL_SCANCODE_J, 0x24, 'J'}, {SDL_SCANCODE_K, 0x25, 'K'}, {SDL_SCANCODE_L, 0x26, 'L'},
    {SDL_SCANCODE_SEMICOLON, 0x27, VK_OEM_1}, {SDL_SCANCODE_APOSTROPHE, 0x28, VK_OEM_7},
    {SDL_SCANCODE_GRAVE, 0x29, VK_OEM_3}, {SDL_SCANCODE_BACKSLASH, 0x2B, VK_OEM_5},
    {SDL_SCANCODE_Z, 0x2C, 'Z'}, {SDL_SCANCODE_X, 0x2D, 'X'}, {SDL_SCANCODE_C, 0x2E, 'C'},
    {SDL_SCANCODE_V, 0x2F, 'V'}, {SDL_SCANCODE_B, 0x30, 'B'}, {SDL_SCANCODE_N, 0x31, 'N'},
    {SDL_SCANCODE_M, 0x32, 'M'}, {SDL_SCANCODE_COMMA, 0x33, VK_OEM_COMMA}, {SDL_SCANCODE_PERIOD, 0x34, VK_OEM_PERIOD},
    {SDL_SCANCODE_SLASH, 0x35, VK_OEM_2},
};
constexpr size_t kPositionCount = std::size(kPositions);

// the keys that stay where they are whatever the layout
struct Fixed {
    SDL_Scancode sc;
    int vk;
};
constexpr Fixed kFixed[] = {
    {SDL_SCANCODE_RETURN, VK_RETURN}, {SDL_SCANCODE_KP_ENTER, VK_RETURN}, {SDL_SCANCODE_ESCAPE, VK_ESCAPE},
    {SDL_SCANCODE_BACKSPACE, VK_BACK}, {SDL_SCANCODE_TAB, VK_TAB}, {SDL_SCANCODE_SPACE, VK_SPACE},
    {SDL_SCANCODE_CAPSLOCK, VK_CAPITAL}, {SDL_SCANCODE_F1, VK_F1}, {SDL_SCANCODE_F2, VK_F2}, {SDL_SCANCODE_F3, VK_F3},
    {SDL_SCANCODE_F4, VK_F4}, {SDL_SCANCODE_F5, VK_F5}, {SDL_SCANCODE_F6, VK_F6}, {SDL_SCANCODE_F7, VK_F7},
    {SDL_SCANCODE_F8, VK_F8}, {SDL_SCANCODE_F9, VK_F9}, {SDL_SCANCODE_F10, VK_F10}, {SDL_SCANCODE_F11, VK_F11},
    {SDL_SCANCODE_F12, VK_F12}, {SDL_SCANCODE_PRINTSCREEN, VK_SNAPSHOT}, {SDL_SCANCODE_SCROLLLOCK, VK_SCROLL},
    {SDL_SCANCODE_PAUSE, VK_PAUSE}, {SDL_SCANCODE_INSERT, VK_INSERT}, {SDL_SCANCODE_HOME, VK_HOME},
    {SDL_SCANCODE_PAGEUP, VK_PRIOR}, {SDL_SCANCODE_DELETE, VK_DELETE}, {SDL_SCANCODE_END, VK_END},
    {SDL_SCANCODE_PAGEDOWN, VK_NEXT}, {SDL_SCANCODE_RIGHT, VK_RIGHT}, {SDL_SCANCODE_LEFT, VK_LEFT},
    {SDL_SCANCODE_DOWN, VK_DOWN}, {SDL_SCANCODE_UP, VK_UP}, {SDL_SCANCODE_NUMLOCKCLEAR, VK_NUMLOCK},
    {SDL_SCANCODE_KP_DIVIDE, VK_DIVIDE}, {SDL_SCANCODE_KP_MULTIPLY, VK_MULTIPLY}, {SDL_SCANCODE_KP_MINUS, VK_SUBTRACT},
    {SDL_SCANCODE_KP_PLUS, VK_ADD}, {SDL_SCANCODE_KP_1, VK_NUMPAD1}, {SDL_SCANCODE_KP_2, VK_NUMPAD2},
    {SDL_SCANCODE_KP_3, VK_NUMPAD3}, {SDL_SCANCODE_KP_4, VK_NUMPAD4}, {SDL_SCANCODE_KP_5, VK_NUMPAD5},
    {SDL_SCANCODE_KP_6, VK_NUMPAD6}, {SDL_SCANCODE_KP_7, VK_NUMPAD7}, {SDL_SCANCODE_KP_8, VK_NUMPAD8},
    {SDL_SCANCODE_KP_9, VK_NUMPAD9}, {SDL_SCANCODE_KP_0, VK_NUMPAD0}, {SDL_SCANCODE_KP_PERIOD, VK_DECIMAL},
    {SDL_SCANCODE_APPLICATION, VK_APPS}, {SDL_SCANCODE_LCTRL, VK_LCONTROL}, {SDL_SCANCODE_LSHIFT, VK_LSHIFT},
    {SDL_SCANCODE_LALT, VK_LMENU}, {SDL_SCANCODE_LGUI, VK_LWIN}, {SDL_SCANCODE_RCTRL, VK_RCONTROL},
    {SDL_SCANCODE_RSHIFT, VK_RSHIFT}, {SDL_SCANCODE_RALT, VK_RMENU}, {SDL_SCANCODE_RGUI, VK_RWIN},
    {SDL_SCANCODE_AC_BACK, VK_BROWSER_BACK},
};

std::array<std::atomic<bool>, 256> g_down{};
// per position, the layout's: the key's code and its unshifted character (0 for none printable)
std::array<std::atomic<int>, kPositionCount> g_live{};
std::array<std::atomic<int>, kPositionCount> g_char{};

// Focused from the start, as a newly started program's window is on Windows: a Wayland compositor may never hand
// the keyboard to a window started from a terminal, and a pause on focus loss would then hold the game before its
// first frame. A focus loss pauses from then on.
std::atomic<bool> g_focused{true};
std::atomic<bool> g_minimized{false};
std::atomic<bool> g_shown{false};
std::atomic<bool> g_clip{false};
RECT g_clip_rect{};  // main thread: Clip and Pin, the only callers with a rect

SDL_Window* Win() { return static_cast<SDL_Window*>(app::Window()); }

// main thread, at the start and when the layout changes
void ReadLayout() {
    int live[kPositionCount] = {};
    bool used[256] = {};
    for (size_t i = 0; i < kPositionCount; i++) {
        SDL_Keycode key = SDL_GetKeyFromScancode(kPositions[i].sc, SDL_KMOD_NONE, true);
        g_char[i] = key > ' ' && key < 0x7F ? std::toupper(int(key)) : 0;
        int letter = key >= 'a' && key <= 'z' ? int(key) - 'a' + 'A' : 0;
        if (letter && !used[letter]) {
            live[i] = letter;
            used[letter] = true;
        }
    }
    for (size_t i = 0; i < kPositionCount; i++)
        if (!live[i] && !used[kPositions[i].vk]) {
            live[i] = kPositions[i].vk;
            used[live[i]] = true;
        }
    for (size_t i = 0, spare = 0; i < kPositionCount; i++) {
        if (live[i]) continue;
        while (spare < kPositionCount && used[kPositions[spare].vk]) spare++;
        if (spare == kPositionCount) break;
        live[i] = kPositions[spare].vk;
        used[live[i]] = true;
    }
    for (size_t i = 0; i < kPositionCount; i++) g_live[i] = live[i];
}

int VkOf(SDL_Scancode sc) {
    for (size_t i = 0; i < kPositionCount; i++)
        if (kPositions[i].sc == sc) return g_live[i];
    for (const Fixed& f : kFixed)
        if (f.sc == sc) return f.vk;
    return 0;
}

void SetKey(int vk, bool down) {
    if (vk <= 0 || vk > 255) return;
    g_down[size_t(vk)] = down;
    // the side-neutral modifiers, as GetAsyncKeyState has them
    g_down[VK_SHIFT] = g_down[VK_LSHIFT] || g_down[VK_RSHIFT];
    g_down[VK_CONTROL] = g_down[VK_LCONTROL] || g_down[VK_RCONTROL];
    g_down[VK_MENU] = g_down[VK_LMENU] || g_down[VK_RMENU];
}

// WM_SETCURSOR's rules (src/app/main.cpp): the arrow over the settings panel and the console, the game's cursor where
// it points (the custom one, cursor.cpp), none in play; a mouse held as relative motion shows none whatever
void RefreshCursorNow() {
    if (!Win() || g_clip) return;
    bool pointing = (input::InMenu() || input::Pointer()) && !input::Movie() && input::KeyboardActive() &&
                    !input::NetSession() && !input::MapDrag();
    bool panel = app::MenuOpen() || app::ConsoleOpen();
    if (!panel && !pointing) {
        SDL_HideCursor();
        return;
    }
    auto* cursor = panel ? nullptr : static_cast<SDL_Cursor*>(app::MenuCursor());
    if (!cursor) cursor = SDL_GetDefaultCursor();
    if (SDL_GetCursor() != cursor) SDL_SetCursor(cursor);
    SDL_ShowCursor();
}

void ApplyClip(void*) {
    if (SDL_Window* w = Win()) SDL_SetWindowRelativeMouseMode(w, g_clip);
    RefreshCursorNow();
}

void DumpThreads() {
    gpu::g_capture = true;
    for (auto& t : kernel::Threads())
        if (t->ctx) {
            LOGI("thread %X", t->id);
            kernel::LogGuestStack(*t->ctx, 32);
        }
}

// the settings panel, hide HUD and texture replacement binds; with Alt held the key is the desktop's
bool HostKey(int vk, bool repeat, bool alt) {
    if (repeat || alt || app::ConsoleOpen()) return false;
    if (input::HostKey(input::KeyEvent::SettingsPanel, vk)) app::ToggleMenu();
    else if (!app::MenuOpen() && input::HostKey(input::KeyEvent::HideHud, vk)) app::g_hide_hud = !app::g_hide_hud;
    else if (!app::MenuOpen() && input::HostKey(input::KeyEvent::ToggleTextures, vk)) app::ToggleTextureReplacement();
    else return false;
    return true;
}

void OnKey(const SDL_KeyboardEvent& k) {
    int vk = VkOf(k.scancode);
    SetKey(vk, k.down);
    if (!k.down || !vk) return;
    // the characters Windows' WM_CHAR has for these keys, which SDL's text has not
    switch (vk) {
        case VK_BACK: input::OnChar(0x08); break;
        case VK_TAB: input::OnChar('\t'); break;
        case VK_RETURN: input::OnChar('\r'); break;
        case VK_ESCAPE: input::OnChar(0x1B); break;
    }
    if (HostKey(vk, k.repeat, (k.mod & SDL_KMOD_ALT) != 0)) return;
    if (vk == VK_F3) DumpThreads();
    if (vk == VK_F4 && !k.repeat && !(k.mod & SDL_KMOD_ALT)) dsound::g_toggle_capture();
    if (vk == VK_ESCAPE && app::MenuOpen() && !app::Capturing()) app::ToggleMenu();
    else if (vk == VK_ESCAPE && app::ConsoleOpen()) app::ToggleConsole();
    if (input::ConsoleKey(vk) && !app::MenuOpen() && !k.repeat) app::ToggleConsole();
}

// UTF-8 text typed, as WM_CHAR's characters
void OnText(const char* s) {
    for (const auto* p = reinterpret_cast<const unsigned char*>(s); *p;) {
        unsigned c = *p++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3F >> more;
        for (; more && (*p & 0xC0) == 0x80; more--) c = c << 6 | (*p++ & 0x3F);
        input::OnChar(c);
    }
}

int ButtonVk(uint8_t button) {
    switch (button) {
        case SDL_BUTTON_LEFT: return VK_LBUTTON;
        case SDL_BUTTON_RIGHT: return VK_RBUTTON;
        case SDL_BUTTON_MIDDLE: return VK_MBUTTON;
        case SDL_BUTTON_X1: return VK_XBUTTON1;
        case SDL_BUTTON_X2: return VK_XBUTTON2;
        default: return 0;
    }
}

}  // namespace

SHORT GetAsyncKeyState(int vk) { return vk > 0 && vk < 256 && g_down[size_t(vk)] ? SHORT(0x8000) : 0; }

UINT MapVirtualKeyExW(UINT code, UINT type, HKL) {
    for (size_t i = 0; i < kPositionCount; i++) {
        if (type == MAPVK_VSC_TO_VK_EX && kPositions[i].scan == code) return UINT(int(g_live[i]));
        if (type == MAPVK_VK_TO_VSC && UINT(int(g_live[i])) == code) return kPositions[i].scan;
        if (type == MAPVK_VK_TO_CHAR && UINT(int(g_live[i])) == code) return UINT(int(g_char[i]));
    }
    return 0;
}

HWND GetForegroundWindow() { return g_focused ? Win() : nullptr; }
bool IsWindowVisible(HWND w) { return w && g_shown; }
bool IsIconic(HWND w) { return w && g_minimized; }

bool ClipCursor(const RECT* r) {
    if (r) g_clip_rect = *r;
    bool on = r != nullptr;
    // at once on the main thread, else queued to it
    if (g_clip.exchange(on) != on) SDL_RunOnMainThread(ApplyClip, nullptr, false);
    return true;
}

bool GetClipCursor(RECT* r) {
    if (!g_clip) return false;
    *r = g_clip_rect;
    return true;
}

bool GetCursorPos(POINT* p) {
    SDL_Window* w = Win();
    if (!w) return false;
    float x = 0, y = 0, density = SDL_GetWindowPixelDensity(w);
    SDL_GetMouseState(&x, &y);
    *p = {int32_t(std::lround(x * density)), int32_t(std::lround(y * density))};
    return true;
}

bool GetClientRect(HWND w, RECT* r) {
    int x = 0, y = 0;
    if (!w || !SDL_GetWindowSizeInPixels(w, &x, &y)) return false;
    *r = {0, 0, x, y};
    return true;
}

bool PostMessageW(HWND, UINT msg, WPARAM, LPARAM) {
    if (msg == WM_SETCURSOR) SDL_RunOnMainThread([](void*) { RefreshCursorNow(); }, nullptr, false);
    return true;
}

void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

namespace platform {

void StartInput() {
    ReadLayout();
    if (SDL_Window* w = Win()) {
        SDL_WindowFlags f = SDL_GetWindowFlags(w);
        g_shown = !(f & SDL_WINDOW_HIDDEN);
        g_minimized = (f & SDL_WINDOW_MINIMIZED) != 0;
        SDL_StartTextInput(w);  // WM_CHAR's characters come as text events
    }
}

void HandleInputEvent(const SDL_Event& e) {
    static float rest_x = 0, rest_y = 0;
    switch (e.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: OnKey(e.key); break;
        case SDL_EVENT_TEXT_INPUT: OnText(e.text.text); break;
        case SDL_EVENT_KEYMAP_CHANGED: ReadLayout(); break;
        case SDL_EVENT_MOUSE_MOTION: {
            // whole counts, the fractions kept for the next motion
            rest_x += e.motion.xrel;
            rest_y += e.motion.yrel;
            int dx = int(rest_x), dy = int(rest_y);
            rest_x -= float(dx);
            rest_y -= float(dy);
            input::OnMouse(dx, dy, 0, false);
            RefreshCursorNow();
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            SetKey(ButtonVk(e.button.button), e.button.down);
            input::OnMouse(0, 0, 0, true);
            if (e.button.button == SDL_BUTTON_LEFT) {
                if (e.button.down) input::OnPress();
                else input::OnClick();
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: {
            int notches = e.wheel.integer_y;
            if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) notches = -notches;
            for (; notches; notches += notches > 0 ? -1 : 1) input::OnMouse(0, 0, notches > 0 ? 1 : -1, false);
            break;
        }
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            LOGI("window: focused");
            g_focused = true;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            // no key comes up while another window has the keyboard
            LOGI("window: focus lost");
            g_focused = false;
            for (auto& d : g_down) d = false;
            input::ReleaseCursor();
            break;
        case SDL_EVENT_WINDOW_SHOWN: g_shown = true; break;
        case SDL_EVENT_WINDOW_HIDDEN: g_shown = false; break;
        case SDL_EVENT_WINDOW_MINIMIZED: g_minimized = true; break;
        case SDL_EVENT_WINDOW_RESTORED: g_minimized = false; break;
        case SDL_EVENT_GAMEPAD_ADDED: input::OnPadAdded(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED: input::OnPadRemoved(e.gdevice.which); break;
    }
}

}  // namespace platform
