// TEMPORARY: what the Linux build does not have yet, as do-nothing stand-ins so the executable links and the game
// runs. Each block goes as its part is ported:
//   AMD FSR 3 (never ready)             -> src/gpu/fsr.cpp and the FidelityFX SDK's Vulkan backend
//   texture dumps and replacements      -> src/gpu/texturedumper.cpp without WIC
//   splash, handover                    -> the SDL window
#include <memory>
#include <string>

#include "app/app.h"
#include "gpu/fsr.h"
#include "gpu/texturedumper.h"

// AMD FSR 3: never ready, so the renderer keeps to its own upscaling
namespace fsr {
void Load() {}
void SetDevice(ID3D12Device*) {}
void SetDevice(VkDevice_T*, VkPhysicalDevice_T*, void*) {}
bool OnVulkan() { return true; }
void Shutdown() {}
bool Upscaling() { return false; }
Status UpscalingStatus() { return Status::NotSupported; }
const char* StatusNote(Status) { return "not ported to Linux yet"; }
bool Upscale(ID3D12GraphicsCommandList*, const Frame&) { return false; }
bool Upscale(VkCommandBuffer_T*, const Frame&) { return false; }
}  // namespace fsr

// texture dumps and replacements: none
namespace gpu::texturedumper {
bool Update() { return false; }
uint32_t Generation() { return 0; }
bool Replacing() { return false; }
uint64_t Key(const TextureDesc&, const FormatInfo&, const uint8_t*, const uint32_t*) { return 0; }
void Dump(uint64_t, const TextureDesc&, const uint8_t*, const uint32_t*) {}
Lookup Take(uint64_t, Image&) { return Lookup::None; }
}  // namespace gpu::texturedumper


// the splash and the relaunch handover: no window held back or handed over
namespace app {

bool HandingOver() { return false; }
void FinishHandover() {}
void SplashFirstFrame() {}

}  // namespace app
