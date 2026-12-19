// TEMPORARY: what the Linux build does not have yet, as do-nothing stand-ins so the executable links and the game
// runs. Each block goes as its part is ported:
//   the boot splash                     -> src/app/splash.cpp on an SDL window
#include "app/app.h"

// the boot splash: none, the window opens at once
namespace app {

void SplashFirstFrame() {}

}  // namespace app
