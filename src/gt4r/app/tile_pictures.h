#pragma once
// Pictures for the Options' tiles that the disc has none for: a keyboard, a phone, a rev counter and a gear wheel, as dark, lit
// objects at an angle with their shadow on the tile, the way the game's own controller, wheel and camera look there. Made here
// (small solids, drawn once when the page first shows them), nothing of the disc's in them.

#include "formats/tex1.h"

#include <string_view>

namespace gt4r::tile_pictures {

inline constexpr const char* kKeyboard = "image/own/keyboard.png";
inline constexpr const char* kTouch = "image/own/touch.png";
inline constexpr const char* kMenu = "image/own/menu.png";
inline constexpr const char* kHud = "image/own/hud.png";

gt3r::Tex1::Image picture(std::string_view path);

} // namespace gt4r::tile_pictures
