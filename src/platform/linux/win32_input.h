#pragma once
// The Win32 input calls src/core/input.cpp (and src/app/focus_pause.cpp) make, on the SDL window, so the bindings,
// the keyboard player's pad and the cursor rules stay the shared code's. Keys keep Windows' virtual-key numbers: the
// bindings in scda.toml name them, and a bind is a key position, as on Windows (input_events.cpp has the tables).
#include <SDL3/SDL.h>

#include <strings.h>

#include <cstdint>

using HWND = SDL_Window*;
using UINT = unsigned int;
using SHORT = int16_t;
using WORD = uint16_t;
using BYTE = uint8_t;
using DWORD = uint32_t;
using WPARAM = uintptr_t;
using LPARAM = intptr_t;
using HKL = void*;

struct POINT {
    int32_t x, y;
};
struct RECT {
    int32_t left, top, right, bottom;
};

// Windows' virtual-key codes
constexpr int VK_LBUTTON = 0x01, VK_RBUTTON = 0x02, VK_MBUTTON = 0x04, VK_XBUTTON1 = 0x05, VK_XBUTTON2 = 0x06,
              VK_BACK = 0x08, VK_TAB = 0x09, VK_RETURN = 0x0D, VK_SHIFT = 0x10, VK_CONTROL = 0x11, VK_MENU = 0x12,
              VK_PAUSE = 0x13, VK_CAPITAL = 0x14, VK_ESCAPE = 0x1B, VK_SPACE = 0x20, VK_PRIOR = 0x21, VK_NEXT = 0x22,
              VK_END = 0x23, VK_HOME = 0x24, VK_LEFT = 0x25, VK_UP = 0x26, VK_RIGHT = 0x27, VK_DOWN = 0x28,
              VK_SNAPSHOT = 0x2C, VK_INSERT = 0x2D, VK_DELETE = 0x2E, VK_LWIN = 0x5B, VK_RWIN = 0x5C, VK_APPS = 0x5D,
              VK_NUMPAD0 = 0x60, VK_NUMPAD1 = 0x61, VK_NUMPAD2 = 0x62, VK_NUMPAD3 = 0x63, VK_NUMPAD4 = 0x64,
              VK_NUMPAD5 = 0x65, VK_NUMPAD6 = 0x66, VK_NUMPAD7 = 0x67, VK_NUMPAD8 = 0x68, VK_NUMPAD9 = 0x69,
              VK_MULTIPLY = 0x6A, VK_ADD = 0x6B, VK_SUBTRACT = 0x6D, VK_DECIMAL = 0x6E, VK_DIVIDE = 0x6F,
              VK_F1 = 0x70, VK_F2 = 0x71, VK_F3 = 0x72, VK_F4 = 0x73, VK_F5 = 0x74, VK_F6 = 0x75, VK_F7 = 0x76,
              VK_F8 = 0x77, VK_F9 = 0x78, VK_F10 = 0x79, VK_F11 = 0x7A, VK_F12 = 0x7B, VK_NUMLOCK = 0x90,
              VK_SCROLL = 0x91, VK_LSHIFT = 0xA0, VK_RSHIFT = 0xA1, VK_LCONTROL = 0xA2, VK_RCONTROL = 0xA3,
              VK_LMENU = 0xA4, VK_RMENU = 0xA5, VK_BROWSER_BACK = 0xA6, VK_LAUNCH_APP2 = 0xB7, VK_OEM_1 = 0xBA,
              VK_OEM_PLUS = 0xBB, VK_OEM_COMMA = 0xBC, VK_OEM_MINUS = 0xBD, VK_OEM_PERIOD = 0xBE, VK_OEM_2 = 0xBF,
              VK_OEM_3 = 0xC0, VK_OEM_4 = 0xDB, VK_OEM_5 = 0xDC, VK_OEM_6 = 0xDD, VK_OEM_7 = 0xDE;

// XInput's controller report, which the shared code fills from SDL on Windows too
struct XINPUT_GAMEPAD {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
};
constexpr WORD XINPUT_GAMEPAD_DPAD_UP = 0x0001, XINPUT_GAMEPAD_DPAD_DOWN = 0x0002, XINPUT_GAMEPAD_DPAD_LEFT = 0x0004,
               XINPUT_GAMEPAD_DPAD_RIGHT = 0x0008, XINPUT_GAMEPAD_START = 0x0010, XINPUT_GAMEPAD_BACK = 0x0020,
               XINPUT_GAMEPAD_LEFT_THUMB = 0x0040, XINPUT_GAMEPAD_RIGHT_THUMB = 0x0080,
               XINPUT_GAMEPAD_LEFT_SHOULDER = 0x0100, XINPUT_GAMEPAD_RIGHT_SHOULDER = 0x0200,
               XINPUT_GAMEPAD_A = 0x1000, XINPUT_GAMEPAD_B = 0x2000, XINPUT_GAMEPAD_X = 0x4000,
               XINPUT_GAMEPAD_Y = 0x8000;
constexpr BYTE XINPUT_GAMEPAD_TRIGGER_THRESHOLD = 30;

constexpr UINT MAPVK_VK_TO_VSC = 0, MAPVK_VK_TO_CHAR = 2, MAPVK_VSC_TO_VK_EX = 3;
constexpr UINT WM_SETCURSOR = 0x20, WM_MOUSEMOVE = 0x200, HTCLIENT = 1;
constexpr int WHEEL_DELTA = 120;  // a wheel notch
inline LPARAM MAKELPARAM(UINT lo, UINT hi) { return LPARAM((lo & 0xFFFF) | (hi & 0xFFFF) << 16); }

// a key or mouse button down now (the top bit), as the window's events left it
SHORT GetAsyncKeyState(int vk);
// the current layout through SDL's keymap: a US scan code's key, a key's scan code, a key's character
UINT MapVirtualKeyExW(UINT code, UINT type, HKL layout);
inline HKL GetKeyboardLayout(DWORD) { return nullptr; }
inline DWORD GetWindowThreadProcessId(HWND, DWORD*) { return 0; }
// the window when it has the keyboard
HWND GetForegroundWindow();
bool IsWindowVisible(HWND w);
bool IsIconic(HWND w);
// any rect keeps the mouse to the window as relative motion (hidden, unmoving), null lets it go; any thread
bool ClipCursor(const RECT* r);
bool GetClipCursor(RECT* r);
inline bool EqualRect(const RECT* a, const RECT* b) {
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}
// the cursor in the window's pixels: "screen" and client coordinates are the same here
bool GetCursorPos(POINT* p);
inline bool ScreenToClient(HWND, POINT*) { return true; }
inline int MapWindowPoints(HWND, HWND, POINT*, UINT) { return 0; }
bool GetClientRect(HWND w, RECT* r);
// WM_SETCURSOR, the only message the input code posts: the cursor shown again by the current rules
bool PostMessageW(HWND w, UINT msg, WPARAM wp, LPARAM lp);
void Sleep(DWORD ms);
inline int _stricmp(const char* a, const char* b) { return strcasecmp(a, b); }
