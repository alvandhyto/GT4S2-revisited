#include "gt4r/race/hud_spots.h"

#include "base/config.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gt4r::race {

namespace {
struct Piece {
    std::string_view key, name;
    HudView view;
    bool original, gt7;
};
constexpr std::array<Piece, kHudPieces> kPieces{{
    {"place", "Position", HudView::Both, true, true},
    {"lap", "Lap count", HudView::Both, true, true},
    {"lap_time", "Lap time", HudView::Both, true, true},
    {"times", "Best & last lap", HudView::Both, true, true},
    {"map", "Course map", HudView::Both, true, true},
    {"board", "Leaderboard", HudView::Both, false, true},
    {"speed", "Speed & revs", HudView::Chase, true, true},
    {"pedals", "Pedals", HudView::Chase, true, true},
    {"tires", "Tires", HudView::Chase, true, true},
    {"fuel", "Fuel & nitrous", HudView::Chase, true, true},
    {"signs", "Warning lights", HudView::Chase, true, true},
    {"g_meter", "G meter", HudView::Chase, true, false},
    {"dials", "Dials", HudView::Driver, true, true},
    {"driver_tires", "Tires", HudView::Driver, true, true},
    {"driver_fuel", "Fuel & nitrous", HudView::Driver, false, true},
    {"driver_g_meter", "G meter", HudView::Driver, true, false},
    {"mirror", "Mirror", HudView::Driver, true, true},
}};
std::string line_of(HudPiece p, bool gt7) { return std::string(gt7 ? "gt7." : "original.") + std::string(hud_piece_key(p)); }
} // namespace

HudView hud_view(HudPiece p) { return kPieces[size_t(p)].view; }
std::string_view hud_piece_key(HudPiece p) { return kPieces[size_t(p)].key; }
std::string_view hud_piece_name(HudPiece p) { return kPieces[size_t(p)].name; }
bool hud_has(HudPiece p, bool gt7) { return gt7 ? kPieces[size_t(p)].gt7 : kPieces[size_t(p)].original; }

std::optional<HudSpot> parse_hud_spot(std::string_view given) {
    const std::string text(given);
    float n[3] = {0, 0, 100};
    const char* p = text.c_str();
    for (int i = 0; i < 3; ++i) {
        char* end = nullptr;
        n[i] = std::strtof(p, &end);
        if (end == p || !std::isfinite(n[i])) return std::nullopt;
        for (p = end; *p == ' ' || *p == '\t';) ++p;
        if (*p == ',') ++p;
        else if (i < 2) return std::nullopt;
    }
    HudSpot s;
    s.x = std::clamp(n[0], -kHudReach, kHudReach), s.y = std::clamp(n[1], -kHudReach, kHudReach);
    s.size = std::clamp(n[2] / 100, kHudSizeMin, kHudSizeMax);
    s.hidden = std::string_view(p).find("hidden") != std::string_view::npos;
    return s;
}

std::string hud_spot_text(const HudSpot& s) {
    char b[64];
    std::snprintf(b, sizeof b, "%.1f, %.1f, %d%s", double(s.x), double(s.y), int(std::lround(s.size * 100)), s.hidden ? ", hidden" : "");
    return b;
}

HudSpots HudSpots::load(const gt3r::IniDocument& config, bool gt7) {
    HudSpots out;
    for (size_t i = 0; i < kHudPieces; ++i)
        if (const auto text = config.get("hud", line_of(HudPiece(i), gt7)))
            if (const auto spot = parse_hud_spot(*text)) out.at[i] = *spot;
    return out;
}

void HudSpots::save(gt3r::IniDocument& config, bool gt7) const {
    for (size_t i = 0; i < kHudPieces; ++i) {
        const std::string key = line_of(HudPiece(i), gt7);
        if (at[i] != HudSpot{}) config.set("hud", key, hud_spot_text(at[i]));
        else if (config.get("hud", key)) config.remove("hud", key);
    }
}

HudBox hud_moved(const HudBox& b, const HudSpot& s, float px, float py) {
    return {px + (b.x - px) * s.size + s.x, py + (b.y - py) * s.size + s.y, b.w * s.size, b.h * s.size};
}

} // namespace gt4r::race
