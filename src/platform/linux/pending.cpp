// TEMPORARY: what the Linux build does not have yet, as do-nothing stand-ins so the executable links and the game
// runs. Each block goes as its part is ported:
//   texture dumps and replacements      -> src/gpu/texturedumper.cpp without WIC
//   the boot splash                     -> src/app/splash.cpp on an SDL window
#include <memory>
#include <string>

#include "app/app.h"
#include "gpu/texturedumper.h"

// texture dumps and replacements: none
namespace gpu::texturedumper {
bool Update() { return false; }
uint32_t Generation() { return 0; }
bool Replacing() { return false; }
uint64_t Key(const TextureDesc&, const FormatInfo&, const uint8_t*, const uint32_t*) { return 0; }
void Dump(uint64_t, const TextureDesc&, const uint8_t*, const uint32_t*) {}
Lookup Take(uint64_t, Image&) { return Lookup::None; }
}  // namespace gpu::texturedumper


// the boot splash: none, the window opens at once
namespace app {

void SplashFirstFrame() {}

}  // namespace app
