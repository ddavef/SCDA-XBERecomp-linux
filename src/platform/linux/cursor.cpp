// The game menus' cursor on Linux, in place of src/app/cursor.cpp and by its rules: cursor.png, or cursor.dds, beside
// the executable, untinted, its top-left pixel on the pointer, its visible part's longer side 17 units of the 480 line
// page; without a file the system arrow stays. An SDL colour cursor, its size in the window's logical units with the
// window's own pixels as an alternate image, which SDL shows on a scaled Wayland display.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "gpu/texturedumper.h"

namespace app {

namespace {

constexpr float kPageHeight = 480.0f, kVisibleSize = 17.0f;
constexpr uint32_t kVisibleAlpha = 32;  // a fainter pixel is edge fringe, not part of the shape
constexpr const char* kFiles[] = {"cursor.png", "cursor.dds"};

std::vector<float> g_image;  // premultiplied B G R A, 0 to 255
uint32_t g_w = 0, g_h = 0;
uint32_t g_extent = 0;  // the longer side of the visible part, image pixels
bool g_read = false;
SDL_Cursor* g_cursor = nullptr;
SDL_Cursor* g_previous = nullptr;
int g_height = 0;  // the frame height g_cursor is sized for, pixels

void ReadCursorFile() {
    g_read = true;
    for (const char* name : kFiles) {
        auto path = ExeDir() / name;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) continue;
        gpu::texturedumper::Image img;
        if (!gpu::texturedumper::ReadImage(path, img)) {
            LOGW("cursor: %s could not be read, trying the next", path.c_str());
            continue;
        }
        uint32_t w = img.width, h = img.height;
        const std::vector<uint8_t>& px = img.levels[0].px;
        g_image.resize(px.size());
        uint32_t x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (uint32_t y = 0; y < h; y++)
            for (uint32_t x = 0; x < w; x++) {
                size_t i = (size_t(y) * w + x) * 4;
                float a = px[i + 3];
                for (int c = 0; c < 3; c++) g_image[i + c] = px[i + c] * a / 255.0f;
                g_image[i + 3] = a;
                if (px[i + 3] >= kVisibleAlpha) {
                    x0 = std::min(x0, x), x1 = std::max(x1, x + 1);
                    y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
                }
            }
        g_w = w;
        g_h = h;
        g_extent = x1 > x0 ? std::max(x1 - x0, y1 - y0) : std::max(w, h);
        LOGI("cursor: %s, %ux%u, visible %u..%u x %u..%u", path.c_str(), w, h, x0, x1, y0, y1);
        return;
    }
}

// one axis's source pixels and weights for each output pixel: a tent as wide as the larger of a source and an output
// pixel, bilinear when enlarging and close to an area average when shrinking
struct Tap {
    uint32_t at;
    float weight;
};

std::vector<std::vector<Tap>> Taps(uint32_t from, uint32_t to) {
    std::vector<std::vector<Tap>> taps(to);
    float scale = float(to) / float(from);
    float radius = std::max(1.0f, 1.0f / scale);
    for (uint32_t o = 0; o < to; o++) {
        float center = (float(o) + 0.5f) / scale - 0.5f;
        float sum = 0;
        for (int s = int(std::ceil(center - radius)); s <= int(std::floor(center + radius)); s++) {
            float weight = 1.0f - std::abs(float(s) - center) / radius;
            if (weight <= 0) continue;
            taps[o].push_back({uint32_t(std::clamp(s, 0, int(from) - 1)), weight});
            sum += weight;
        }
        for (Tap& t : taps[o]) t.weight /= sum;
    }
    return taps;
}

// the image at the size that frame_height pixels of page ask for, straight alpha as a cursor wants it
SDL_Surface* Scaled(float frame_height) {
    float scale = frame_height * kVisibleSize / kPageHeight / float(g_extent);
    uint32_t cw = std::max(1u, uint32_t(std::lround(g_w * scale)));
    uint32_t ch = std::max(1u, uint32_t(std::lround(g_h * scale)));
    // across, then down
    std::vector<std::vector<Tap>> across = Taps(g_w, cw), down = Taps(g_h, ch);
    std::vector<float> rows(size_t(cw) * g_h * 4, 0.0f);
    for (uint32_t y = 0; y < g_h; y++)
        for (uint32_t x = 0; x < cw; x++)
            for (const Tap& t : across[x])
                for (int c = 0; c < 4; c++)
                    rows[(size_t(y) * cw + x) * 4 + c] += g_image[(size_t(y) * g_w + t.at) * 4 + c] * t.weight;
    SDL_Surface* s = SDL_CreateSurface(int(cw), int(ch), SDL_PIXELFORMAT_BGRA32);
    if (!s) return nullptr;
    for (uint32_t y = 0; y < ch; y++) {
        auto* out = static_cast<uint8_t*>(s->pixels) + size_t(y) * s->pitch;
        for (uint32_t x = 0; x < cw; x++) {
            float p[4] = {};
            for (const Tap& t : down[y])
                for (int c = 0; c < 4; c++) p[c] += rows[(size_t(t.at) * cw + x) * 4 + c] * t.weight;
            float a = std::clamp(p[3], 0.0f, 255.0f);
            for (int c = 0; c < 3; c++) out[x * 4 + c] = uint8_t(a > 0 ? std::clamp(p[c] * 255.0f / a + 0.5f, 0.0f, 255.0f) : 0);
            out[x * 4 + 3] = uint8_t(a + 0.5f);
        }
    }
    return s;
}

// density: the window's pixels to its logical units
SDL_Cursor* Build(int frame_height, float density) {
    SDL_Surface* base = Scaled(float(frame_height) / density);
    if (!base) return nullptr;
    if (density > 1.01f) {
        if (SDL_Surface* full = Scaled(float(frame_height))) {
            SDL_AddSurfaceAlternateImage(base, full);
            SDL_DestroySurface(full);
        }
    }
    SDL_Cursor* cursor = SDL_CreateColorCursor(base, 0, 0);
    SDL_DestroySurface(base);
    return cursor;
}

}  // namespace

// main thread; null for the system arrow
void* MenuCursor() {
    if (!g_read) ReadCursorFile();
    auto* window = static_cast<SDL_Window*>(Window());
    int pw = 0, ph = 0, lw = 0, lh = 0;
    if (g_image.empty() || !window || !SDL_GetWindowSizeInPixels(window, &pw, &ph) ||
        !SDL_GetWindowSize(window, &lw, &lh) || lh <= 0)
        return nullptr;
    // the frame is shown in the middle of the window
    int frame_height = int(std::min(float(ph), float(pw) / Aspect()));
    if (frame_height <= 0) return nullptr;
    if (frame_height != g_height || !g_cursor) {
        SDL_Cursor* cursor = Build(frame_height, float(ph) / float(lh));
        if (!cursor) return nullptr;
        // the one on screen goes a rebuild later, never while it is shown
        if (g_previous) SDL_DestroyCursor(g_previous);
        g_previous = g_cursor;
        g_cursor = cursor;
        g_height = frame_height;
    }
    return g_cursor;
}

}  // namespace app
