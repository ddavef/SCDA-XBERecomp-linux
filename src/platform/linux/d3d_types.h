#pragma once
// The few Direct3D and Windows types the shared renderer code (src/gpu/backend_common.h) names, for the Vulkan
// renderer on Linux: a rectangle, the primitive topologies, and a shader's compiled code as a blob. Not COM: a blob
// is its bytes, shared by whoever holds it, so DXC's own Windows types (dxc/WinAdapter.h) never meet these.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <dxgiformat.h>

// 32 bits as on Windows; DXC's own header for Linux (dxc/WinAdapter.h) makes LONG a long, so DXC stays in a file of
// its own (platform/linux/dxc.cpp)
using UINT = unsigned int;
using LONG = int32_t;

struct RECT {
    LONG left, top, right, bottom;
};

enum D3D_PRIMITIVE_TOPOLOGY {
    D3D_PRIMITIVE_TOPOLOGY_UNDEFINED = 0,
    D3D_PRIMITIVE_TOPOLOGY_POINTLIST = 1,
    D3D_PRIMITIVE_TOPOLOGY_LINELIST = 2,
    D3D_PRIMITIVE_TOPOLOGY_LINESTRIP = 3,
    D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST = 4,
    D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP = 5,
};

class ID3DBlob {
public:
    explicit ID3DBlob(size_t size) : bytes_(size) {}
    ID3DBlob(const void* data, size_t size) : bytes_(size) {
        if (size) std::memcpy(bytes_.data(), data, size);
    }
    void* GetBufferPointer() { return bytes_.data(); }
    size_t GetBufferSize() const { return bytes_.size(); }

private:
    std::vector<uint8_t> bytes_;
};

namespace Microsoft::WRL {

// what the shared code does with a ComPtr<ID3DBlob>: holds it, passes Get() on, tests and drops it
template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(std::nullptr_t) {}
    explicit ComPtr(std::shared_ptr<T> p) : p_(std::move(p)) {}
    T* Get() const { return p_.get(); }
    T* operator->() const { return p_.get(); }
    explicit operator bool() const { return p_ != nullptr; }
    bool operator==(std::nullptr_t) const { return p_ == nullptr; }
    void Reset() { p_.reset(); }

private:
    std::shared_ptr<T> p_;
};

}  // namespace Microsoft::WRL

// _wfopen as the shared code calls it: a path's c_str() is already narrow on Linux, the mode ("rb") wide
#include <cstdio>
inline FILE* _wfopen(const char* path, const wchar_t* mode) {
    char m[8] = {};
    for (size_t i = 0; i + 1 < sizeof(m) && mode[i]; i++) m[i] = char(mode[i]);
    return std::fopen(path, m);
}

// a blob of these bytes, or of size bytes to fill
inline Microsoft::WRL::ComPtr<ID3DBlob> MakeBlob(const void* data, size_t size) {
    return Microsoft::WRL::ComPtr<ID3DBlob>(std::make_shared<ID3DBlob>(data, size));
}
inline Microsoft::WRL::ComPtr<ID3DBlob> MakeBlob(size_t size) {
    return Microsoft::WRL::ComPtr<ID3DBlob>(std::make_shared<ID3DBlob>(size));
}
