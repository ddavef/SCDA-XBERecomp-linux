// What AMD's FSR SDK (third_party/fidelityfx) takes from Microsoft's C library and compiler, for its Vulkan half and
// the glue that includes its headers, which are kept as AMD ships them: CMakeLists.txt includes this ahead of each
#pragma once
#include <cmath>
#include <codecvt>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <locale>

// its API header marks the entry points for a DLL whatever it is built as; a static library here
#define __declspec(x)

#ifndef _countof
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define UNREFERENCED_PARAMETER(x) ((void)(x))
#define _TRUNCATE (static_cast<size_t>(-1))

// copies cut short to the destination's size, always ended; 0 as Microsoft's return
inline int wcscpy_s(wchar_t* dst, size_t size, const wchar_t* src) {
    if (!dst || !size) return 22;
    size_t i = 0;
    for (; src && src[i] && i + 1 < size; i++) dst[i] = src[i];
    dst[i] = 0;
    return 0;
}
template <size_t N>
int wcscpy_s(wchar_t (&dst)[N], const wchar_t* src) {
    return wcscpy_s(dst, N, src);
}

// count chars at most (_TRUNCATE: as many as fit)
inline int strncpy_s(char* dst, size_t size, const char* src, size_t count) {
    if (!dst || !size) return 22;
    size_t n = src ? strnlen(src, count < size - 1 ? count : size - 1) : 0;
    if (n) std::memcpy(dst, src, n);
    dst[n] = 0;
    return 0;
}
inline int strcpy_s(char* dst, size_t size, const char* src) { return strncpy_s(dst, size, src, _TRUNCATE); }
template <size_t N>
int strcpy_s(char (&dst)[N], const char* src) {
    return strcpy_s(dst, N, src);
}

#define swprintf_s swprintf

// The contexts' room, in uint32s: AMD sizes it for Windows' 2 byte wchar_t, and the names the SDK keeps in its contexts
// double here, past the default (FSR's upscaler: about 820 KB in 512). Every SDK source and its glue see this one
#include "api/internal/ffx_internal_types.h"
#undef FFX_SDK_DEFAULT_CONTEXT_SIZE
#define FFX_SDK_DEFAULT_CONTEXT_SIZE (1024 * 256)
