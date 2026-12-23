#pragma once
// What the SDK's sound capture (runtime/xdk/sound_capture.cpp) takes from Microsoft's C library, forced into it
// (CMakeLists.txt): paths are narrow here, the modes stay wide
#include <cstdio>

inline std::FILE* _wfopen(const char* path, const wchar_t* mode) {
    char narrow[8] = {};
    for (int i = 0; mode[i] && i < 7; i++) narrow[i] = char(mode[i]);
    return std::fopen(path, narrow);
}
