#pragma once
// DXC (libdxcompiler.so) for src/gpu/spirv.cpp and FSR's shaders (src/gpu/fsr/shader_blobs.cpp), in plain types:
// DXC's own Windows types for Linux (dxc/WinAdapter.h) stay in dxc.cpp, away from the renderer's (d3d_types.h)
#include <cstdint>
#include <string>
#include <vector>

namespace platform {

// src compiled with DXC's command line arguments; the bytes it made, or false with the compiler's errors. With
// includes, its #includes are read from the disk: the folder of the file args name, and -I's
bool DxcCompile(const std::string& src, const std::vector<const wchar_t*>& args, std::vector<uint8_t>& out,
                std::string& errors, bool includes = false);

}  // namespace platform
