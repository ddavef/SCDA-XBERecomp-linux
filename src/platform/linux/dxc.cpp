// DXC, loaded at run time as dxcompiler.dll is on Windows (src/gpu/spirv.cpp, src/gpu/fsr/shader_blobs.cpp)
#include "platform/linux/dxc.h"

#include <dlfcn.h>

#include <filesystem>

#include <dxc/dxcapi.h>

namespace platform {

namespace {

DxcCreateInstanceProc Dxc() {
    static DxcCreateInstanceProc create = [] {
        // a release's own beside the executable (its runtime container has none), else the system's
        std::error_code ec;
        std::string own = (std::filesystem::canonical("/proc/self/exe", ec).parent_path() / "libdxcompiler.so").string();
        void* m = nullptr;
        for (const char* name : {own.c_str(), "libdxcompiler.so", "libdxcompiler.so.3.7"})
            if (!m) m = dlopen(name, RTLD_NOW | RTLD_LOCAL);
        return reinterpret_cast<DxcCreateInstanceProc>(m ? dlsym(m, "DxcCreateInstance") : nullptr);
    }();
    return create;
}

}  // namespace

bool DxcCompile(const std::string& src, const std::vector<const wchar_t*>& args, std::vector<uint8_t>& out,
                std::string& errors, bool includes) {
    // a compiler is not to be shared between threads: one per build thread
    thread_local CComPtr<IDxcCompiler3> compiler;
    thread_local CComPtr<IDxcUtils> utils;
    thread_local CComPtr<IDxcIncludeHandler> files;
    if (!compiler && (!Dxc() || FAILED(Dxc()(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))))) {
        errors = "libdxcompiler.so not found: install the DirectX Shader Compiler (directx-shader-compiler)";
        return false;
    }
    if (includes && !files) {
        if (!utils) Dxc()(CLSID_DxcUtils, IID_PPV_ARGS(&utils));
        if (utils) utils->CreateDefaultIncludeHandler(&files);
        if (!files) {
            errors = "DXC made no include handler";
            return false;
        }
    }
    DxcBuffer buf{src.data(), src.size(), DXC_CP_UTF8};
    CComPtr<IDxcResult> result;
    HRESULT status = E_FAIL;
    std::vector<LPCWSTR> argv(args.begin(), args.end());
    IDxcIncludeHandler* handler = includes ? static_cast<IDxcIncludeHandler*>(files) : nullptr;
    HRESULT hr = compiler->Compile(&buf, argv.data(), UINT32(argv.size()), handler, IID_PPV_ARGS(&result));
    if (SUCCEEDED(hr) && result) result->GetStatus(&status);
    if (FAILED(status)) {
        CComPtr<IDxcBlobUtf8> err;
        if (result) result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&err), nullptr);
        errors = err && err->GetStringLength() ? err->GetStringPointer() : "no compiler output";
        return false;
    }
    CComPtr<IDxcBlob> code;
    result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&code), nullptr);
    if (!code) {
        errors = "no SPIR-V out";
        return false;
    }
    auto* bytes = static_cast<const uint8_t*>(code->GetBufferPointer());
    out.assign(bytes, bytes + code->GetBufferSize());
    return true;
}

}  // namespace platform
