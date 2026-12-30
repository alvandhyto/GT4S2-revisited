#pragma once

// Where the player put the parts of the race display (ours; the HUD Layout page, app/screen_hud_editor.cpp): how far each is from
// its first place, its size, and whether it is hidden. The disc's display and the one after Gran Turismo 7's have places of their
// own each; a mod's HUD has its own file. Pure: config.ini's lines read and written; the drawing is app/race_hud.cpp's.
//
//   [hud]
//   original.speed = -40, -12, 120        ; canvas units (480 the picture's height) to the right and down, percent
//   gt7.map = 0, 0, 100, hidden           ; (only what was changed is there)

#include "gt4r/base/types.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace gt3r {
class IniDocument;
}

namespace gt4r::race {

// The parts that move, each as one. The driver's views have a panel (Dials) in place of the chase views' meters, and the tires,
// the fuel and the G meter in other places, so theirs are parts of their own.
enum class HudPiece : u8 {
    Place, Lap, LapTime, Times, Map, Board, // in every view (Board: Gran Turismo 7 style's list of the cars)
    Speed, Pedals, Tires, Fuel, Signs, GMeter, // the chase views
    Dials, DriverTires, DriverFuel, DriverGMeter, Mirror, // the driver's
    Count
};
inline constexpr size_t kHudPieces = size_t(HudPiece::Count);

struct HudSpot {
    float x = 0, y = 0; // canvas units from the first place
    float size = 1;     // about the part's side of the picture
    bool hidden = false;
    bool operator==(const HudSpot&) const = default;
    bool moved() const { return x != 0 || y != 0 || size != 1; }
};
inline constexpr float kHudSizeMin = 0.5f, kHudSizeMax = 2.0f, kHudReach = 1200;

enum class HudView : u8 { Both, Chase, Driver };
HudView hud_view(HudPiece p);
std::string_view hud_piece_key(HudPiece p);  // "speed"
std::string_view hud_piece_name(HudPiece p); // "Speed & revs"
// Whether the display (the disc's, or `gt7`) has the part.
bool hud_has(HudPiece p, bool gt7);

std::optional<HudSpot> parse_hud_spot(std::string_view text);
std::string hud_spot_text(const HudSpot& s);

struct HudSpots {
    std::array<HudSpot, kHudPieces> at{};
    HudSpot& operator[](HudPiece p) { return at[size_t(p)]; }
    const HudSpot& operator[](HudPiece p) const { return at[size_t(p)]; }
    bool operator==(const HudSpots&) const = default;
    static HudSpots load(const gt3r::IniDocument& config, bool gt7);
    void save(gt3r::IniDocument& config, bool gt7) const; // (a part in its first place has no line)
};

// The mirror's box (canvas units) where the player put it.
struct HudBox {
    float x = 0, y = 0, w = 0, h = 0;
};
HudBox hud_moved(const HudBox& b, const HudSpot& s, float pivot_x, float pivot_y);

} // namespace gt4r::race
