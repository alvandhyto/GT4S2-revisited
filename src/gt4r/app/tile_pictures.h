#pragma once
// Signs for the Options' tiles that the disc has no picture for: a keyboard, a touch screen and a menu of tiles, in the flat light grey of the
// game's own signs there (LAN Settings, 2-Player Battle).

#include "formats/tex1.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace gt4r::tile_pictures {

inline constexpr const char* kKeyboard = "image/own/keyboard.png";
inline constexpr const char* kTouch = "image/own/touch.png";
inline constexpr const char* kMenu = "image/own/menu.png";

// How far (x, y) is inside a box with round corners, below 0 outside.
inline float inside(float x, float y, float left, float top, float w, float h, float round) {
    const float dx = std::fabs(x - left - w / 2) - w / 2 + round, dy = std::fabs(y - top - h / 2) - h / 2 + round;
    return round - std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) - std::min(std::max(dx, dy), 0.0f);
}

inline bool keyboard(float x, float y) { // (in the tile's picture, 99 x 68)
    if (inside(x, y, 15, 17, 69, 36, 4) < 0) return false;
    for (int row = 0; row < 3; ++row)
        for (int key = 0; key < 9; ++key)
            if (inside(x, y, 19 + float(key) * 6.9f, 21 + float(row) * 7.2f, 5.2f, 5.2f, 1) >= 0) return false;
    return inside(x, y, 19, 42.8f, 8, 5.4f, 1) < 0 && inside(x, y, 29, 42.8f, 41, 5.4f, 1) < 0 && inside(x, y, 72, 42.8f, 7.6f, 5.4f, 1) < 0;
}

inline bool touch(float x, float y) { // a phone on its side: the pad's cross, two buttons
    if (inside(x, y, 14, 16, 71, 38, 7) < 0) return false;
    if (inside(x, y, 18, 20, 63, 30, 4) < 0) return true;
    return inside(x, y, 24, 32, 16, 6, 1) >= 0 || inside(x, y, 29, 27, 6, 16, 1) >= 0 || std::hypot(x - 72, y - 30) < 4.6f || std::hypot(x - 62, y - 39) < 4.6f;
}

inline bool menu(float x, float y) { // three by two tiles
    for (int row = 0; row < 2; ++row)
        for (int column = 0; column < 3; ++column)
            if (inside(x, y, 20 + float(column) * 21, 14 + float(row) * 22, 17, 18, 2.5f) >= 0) return true;
    return false;
}

inline gt3r::Tex1::Image picture(std::string_view path) {
    constexpr int kScale = 3, kPart = 3; // (pixels a unit; places looked at in a pixel, each way)
    const auto shape = path == kTouch ? touch : path == kMenu ? menu : keyboard;
    const auto share = [&](float x, float y) {
        int in = 0;
        for (int j = 0; j < kPart; ++j)
            for (int i = 0; i < kPart; ++i) in += shape(x + (float(i) + 0.5f) / (kScale * kPart), y + (float(j) + 0.5f) / (kScale * kPart));
        return float(in) / (kPart * kPart);
    };
    gt3r::Tex1::Image out;
    out.width = 99 * kScale, out.height = 68 * kScale, out.original_width = 99, out.original_height = 45;
    out.rgba.reserve(size_t(out.width) * out.height);
    for (u32 py = 0; py < out.height; ++py)
        for (u32 px = 0; px < out.width; ++px) {
            const float x = float(px) / kScale, y = float(py) / kScale;
            const float face = share(x, y), shadow = share(x - 1.4f, y - 1.4f) * 0.45f * (1 - face), all = face + shadow;
            const u32 grey = all > 0 ? u32(212 * face / all + 40 * shadow / all) : 0;
            out.rgba.push_back(grey | grey << 8 | grey << 16 | u32(all * 255.0f + 0.5f) << 24);
        }
    return out;
}

} // namespace gt4r::tile_pictures
