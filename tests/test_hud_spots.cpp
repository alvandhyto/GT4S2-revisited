// The race display's parts where the player put them (race/hud_spots.h).
#include "test_framework.h"

#include "base/config.h"
#include "gt4r/race/hud_spots.h"

using namespace gt4r::race;

TEST(hud_spots_kept_in_the_settings) {
    gt3r::IniDocument ini = gt3r::IniDocument::parse("[hud]\noriginal.map = 1, 2\noriginal.lap = 5, 6, 900\n");
    HudSpots s = HudSpots::load(ini, false);
    CHECK(s[HudPiece::Map] == HudSpot{});                                             // (no size: not a place)
    CHECK(s[HudPiece::Lap].x == 5 && s[HudPiece::Lap].size == kHudSizeMax);           // (the size within its bounds)
    s = {};
    s[HudPiece::Speed] = {-40.5f, 12, 1.2f, false};
    s[HudPiece::Mirror] = {0, 0, 1, true};
    s.save(ini, false);
    CHECK(ini.get("hud", "original.speed").value_or("") == "-40.5, 12.0, 120" && ini.get("hud", "original.mirror").value_or("") == "0.0, 0.0, 100, hidden");
    CHECK(!ini.get("hud", "original.lap") && !ini.get("hud", "original.place"));      // (first places: no lines)
    CHECK(HudSpots::load(gt3r::IniDocument::parse(ini.serialize()), false) == s);
    CHECK(HudSpots::load(ini, true) == HudSpots{});                                   // (the other display's are its own)
    CHECK(!s[HudPiece::Mirror].moved() && s[HudPiece::Speed].moved());
}

TEST(hud_spots_move_and_size_a_box) {
    const HudBox b = hud_moved({190, 18, 260, 60}, {10, 5, 0.5f, false}, 320, 0);
    CHECK(b.x == 265 && b.y == 14 && b.w == 130 && b.h == 30);
}
