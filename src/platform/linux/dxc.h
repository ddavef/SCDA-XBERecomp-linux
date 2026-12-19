#pragma once
// The system's DXC (libdxcompiler.so) for src/gpu/spirv.cpp, in plain types: DXC's own Windows types for Linux
// (dxc/WinAdapter.h) stay in dxc.cpp, away from the renderer's (d3d_types.h)
#include <cstdint>
#include <string>
#include <vector>

namespace platform {

// src compiled with DXC's command line arguments; the bytes it made, or false with the compiler's errors
bool DxcCompile(const std::string& src, const std::vector<const wchar_t*>& args, std::vector<uint8_t>& out,
                std::string& errors);

}  // namespace platform
