#pragma once
// The Options' top page (the project option's OptionRoot) as GT4 R-Spec has it, wherever it runs: the menus
// (app/screen_menu_viewer.cpp) and a race's own menus before and after it (app/screen_race.cpp).
// The app's settings are part of it, each a tile that opens its page at once, as the game's own tiles do:
//   - Screen is Graphics (Settings > Display's rows);
//   - General has a second row: Audio, Views, Saves & Disc, the HUD Layout and the R-Spec Menu (not in a race, which it would leave);
//   - Controllers has a tile for each kind of device (Touch on phones and tablets, Controller, Keyboard, Wheel: player 1's) and
//     Player 2, in place of the page's ten tiles.
// The added ones are the page's own controller tiles (each port's DUALSHOCK 2 and wheels) in new places, with other pictures of
// the disc; the ones left over are hidden and the tiles under them move up. All have help lines of their own under the page.
// The tiles (Item, Item0, ...) are told apart by their pictures, the same on every disc's language, before they are changed.

#include "gt4r/app/app.h"
#include "gt4r/app/game_options.h"
#include "gt4r/app/tile_pictures.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/menu/project.h"
#include "gt4r/menu/runtime.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gt4r {

class OptionsTiles {
public:
    // (in the order they are placed in their section)
    enum class Tile { None, Graphics, Audio, Views, Saves, Hud, Rspec, Touch, Controller, Keyboard, Wheel, Player2 };

    // Each picture, before the keys reach the page and before it is drawn: the tiles as ours.
    // (`touch`: a touch screen, which has a tile; `rspec`: the R-Spec Menu has one)
    void tidy(menu::Runtime& rt, bool touch, bool rspec = false) {
        menu::LiveWidget* page = options_page(rt);
        if (page && page->name == "MonitorRoot") return tidy_monitor(rt, *page);
        const std::shared_ptr<menu::LiveWidget> scroll = page ? page->child("ScrollWindow") : nullptr;
        const std::shared_ptr<menu::LiveWidget> clip = scroll ? scroll->child("clip") : nullptr;
        const std::shared_ptr<menu::LiveWidget> space = clip ? clip->child("space") : nullptr;
        if (!space) return;
        const auto set = [](menu::LiveWidget& w, const char* what, float v) {
            const std::optional<menu::Rect> r = w.data.rect("geometry");
            const float now = !r ? -1e9f : what[0] == 'x' ? r->x : what[0] == 'y' ? r->y : r->h;
            if (now != v) w.set_property(what, script::Value::number(v));
        };
        // (the page as it laid itself out: its grid, and how far the space reaches past its last tile)
        if (tidied_page_.lock().get() != page) tidied_page_ = page->self(), grid_ = grid_of(*space), ours_.clear(), last_ = Tile::None;
        if (!grid_) return;
        const Grid& g = *grid_;
        // The sections as they are shown: a header and its tiles, the hidden ones left out, ours in their sections.
        struct Section {
            menu::LiveWidget* header = nullptr;
            std::vector<menu::LiveWidget*> tiles;
        };
        std::vector<Section> sections;
        std::vector<std::pair<Tile, menu::LiveWidget*>> general, controllers;
        size_t controllers_at = 0;
        for (const std::shared_ptr<menu::LiveWidget>& w : space->children) {
            const std::string picture = picture_of(*w);
            if (picture.empty()) { // a section's header (Group, Group0, ...)
                if (w->visible()) sections.push_back({w.get(), {}});
                continue;
            }
            if (sections.empty()) sections.emplace_back();
            if (const Tile first = tile_of(picture); first != Tile::None && !ours_.count(w->name) && (first != Tile::Touch || touch) && (first != Tile::Rspec || rspec)) dress(rt, *w, first);
            const Tile tile = ours(*w);
            if (tile == Tile::None && folded(picture) && w->visible()) w->set_property("visible", script::Value::integer(0));
            if (!w->visible()) continue;
            if (tile == Tile::Audio || tile == Tile::Views || tile == Tile::Saves || tile == Tile::Hud || tile == Tile::Rspec) general.emplace_back(tile, w.get());
            else if (tile >= Tile::Touch) controllers.emplace_back(tile, w.get()), controllers_at = sections.size() - 1;
            else sections.back().tiles.push_back(w.get());
        }
        if (sections.empty()) return;
        std::sort(general.begin(), general.end()), std::sort(controllers.begin(), controllers.end());
        for (const auto& [tile, w] : controllers) sections[controllers_at].tiles.push_back(w);
        // Placed as the page places them: each section's header, then rows of tiles under it.
        float y = g.top;
        const auto row_of = [&](size_t column, menu::LiveWidget& w) { set(w, "x", g.left + float(column) * g.column_step), set(w, "y", y); };
        for (size_t s = 0; s < sections.size(); ++s) {
            if (menu::LiveWidget* header = sections[s].header) {
                set(*header, "y", y);
                if (const std::optional<menu::Rect> r = header->data.rect("geometry")) y += r->h;
            }
            size_t column = 0;
            const auto place = [&](menu::LiveWidget& w) {
                if (column == size_t(g.columns)) y += g.row_step, column = 0;
                row_of(column++, w);
            };
            for (menu::LiveWidget* w : sections[s].tiles) place(*w);
            if (s == 0 && !general.empty()) { // (a row of their own)
                if (column) y += g.row_step, column = 0;
                for (const auto& [tile, w] : general) place(*w);
            }
            if (column) y += g.row_step;
        }
        // The space as far past its last tile as before.
        if (g.space_h > 0) set(*space, "h", g.space_h - (g.end - y));
        // Our tiles' help lines under the page (the page's script puts the game's there as a tile takes the focus).
        // (The exit sign and the question it asks keep the last tile's line, as the page's script does.)
        const std::shared_ptr<menu::LiveWidget> on = page->focus.lock();
        if (on && on->parent_widget() == space.get()) last_ = ours(*on);
        const Tile focused = last_;
        const std::shared_ptr<menu::LiveWidget> tips = focused != Tile::None ? page->child("ToolTip") : nullptr;
        if (const std::shared_ptr<menu::LiveWidget> tip = tips ? tips->child("tip") : nullptr) {
            const std::string help = look_of(focused).help;
            if (tip->data.text("value") != help) tip->set_property("value", script::Value::string(help));
        }
    }

    // After the keys and the pointer reach the page, before its update: Accept (a press, a click or a tap) on one of ours is
    // taken back: what to open, None when nothing.
    Tile take_accept(menu::Runtime& rt) {
        const Tile tile = focused_tile(rt);
        return tile != Tile::None && rt.take_key(menu::Key::Accept) ? tile : Tile::None;
    }

private:
    // What a tile of ours says: its label, its line of help, its picture ("" its own) and how wide that is drawn, of the tile's own.
    struct TileLook {
        const char *label, *help, *picture = "";
        float width = 1;
    };
    static TileLook look_of(Tile tile) {
        switch (tile) {
        case Tile::Graphics: return {"Graphics", "Graphics Settings: Configure the picture's shape, resolution, frame rate and detail."};
        case Tile::Audio: return {"Audio", "Audio Settings: Choose the output device, the volumes and your own music.", "image/option/Sound.png"};
        case Tile::Views: return {"Views", "View Settings: Choose the race's views, your own cameras and the replays' effects.", "image/option/Camera.png"};
        case Tile::Saves: return {"Saves & Disc", "Saves & Disc: Manage saved games, folders, the disc image and updates.", kSavePicture, 49.0f / 99.0f};
        case Tile::Hud: return {"HUD Layout", "HUD Layout: Move, resize and hide the parts of the race display.", tile_pictures::kHud};
        case Tile::Rspec: return {"R-Spec Menu", "R-Spec Menu: Quick race, event creator, car database, save editor, mods and more.", tile_pictures::kMenu};
        case Tile::Touch: return {"Touch", "Touch Settings: Choose how the touch screen steers, and place and size its buttons.", tile_pictures::kTouch};
        case Tile::Controller: return {"Controller", "Controller Settings: Set up player 1's controller, its buttons, steering and vibration."};
        case Tile::Keyboard: return {"Keyboard", "Keyboard Settings: Choose the keys for racing and for the menus.", tile_pictures::kKeyboard};
        case Tile::Wheel: return {"Wheel", "Wheel Settings: Set up a steering wheel, its force feedback, clutch and shifter."};
        case Tile::Player2: return {"Player 2", "Player 2's Controls: Set up the second player's controller, keyboard or wheel."};
        case Tile::None: break;
        }
        return {"", ""};
    }
    static constexpr const char* kSavePicture = "image/gtmode/home/save.png"; // (the map's home page's)

    // A tile of the page's made ours.
    void dress(menu::Runtime& rt, menu::LiveWidget& w, Tile tile) {
        ours_[w.name] = tile;
        TileLook look = look_of(tile);
        if (look.picture == std::string_view(kSavePicture) && !(rt.project() && rt.project()->load_pack("/projects/gtmode", "HomeRoot")))
            look.picture = "image/option/Misc.png", look.width = 1;
        for (const char* own : {tile_pictures::kTouch, tile_pictures::kKeyboard, tile_pictures::kMenu, tile_pictures::kHud})
            if (look.picture == std::string_view(own) && rt.project() && !rt.project()->has_own_image(own)) rt.project()->add_image(own, tile_pictures::picture(own));
        if (const std::shared_ptr<menu::LiveWidget> label = w.child("label")) label->set_property("text", script::Value::string(look.label));
        const std::shared_ptr<menu::LiveWidget> picture = w.child("bg");
        if (!picture || !*look.picture) return;
        picture->set_property("image_path", script::Value::string(look.picture));
        if (const std::optional<menu::Rect> r = picture->data.rect("geometry"); r && look.width < 1) {
            picture->set_property("w", script::Value::number(r->w * look.width));
            picture->set_property("x", script::Value::number(r->x + r->w * (1 - look.width) / 2));
        }
    }
    Tile ours(const menu::LiveWidget& w) const {
        const auto it = ours_.find(w.name);
        return it == ours_.end() ? Tile::None : it->second;
    }

    // The tiles' grid as the page laid it out: the first header's place, the first tile's left, the tiles across a row and
    // their steps across and down (a section's next header a row's step under its last row), the space's height and where
    // its last row ends.
    struct Grid {
        float top = 0, left = 0, column_step = 0, row_step = 0, space_h = 0, end = 0;
        int columns = 0;
    };
    static std::optional<Grid> grid_of(const menu::LiveWidget& space) {
        Grid g;
        if (const std::optional<menu::Rect> r = space.data.rect("geometry")) g.space_h = r->h;
        bool any = false, header_seen = false, section_tiles = false;
        float first_y = 0, row_y = 0, last_row = -1;
        int in_row = 0;
        for (const std::shared_ptr<menu::LiveWidget>& w : space.children) {
            const std::optional<menu::Rect> r = w->data.rect("geometry");
            if (!r || !w->visible()) continue;
            if (picture_of(*w).empty()) { // a header: the gap from the row above it is a row's step
                if (!header_seen) g.top = r->y, header_seen = true;
                if (section_tiles && g.row_step <= 0) g.row_step = r->y - last_row;
                section_tiles = false;
                continue;
            }
            if (!any) any = true, g.left = r->x, first_y = row_y = r->y;
            if (r->y == first_y) {
                ++in_row;
                if (in_row == 2) g.column_step = r->x - g.left;
            } else if (r->y != row_y && g.row_step <= 0) {
                g.row_step = r->y - row_y;
            }
            row_y = r->y, last_row = r->y, section_tiles = true;
        }
        g.columns = in_row;
        if (!any || g.columns < 2 || g.column_step <= 0 || g.row_step <= 0) return std::nullopt;
        g.end = last_row + g.row_step;
        return g;
    }

    static menu::LiveWidget* options_page(menu::Runtime& rt) {
        if (rt.finished() || !rt.project() || rt.project()->name() != "option") return nullptr;
        menu::LiveWidget* page = rt.current_page();
        return page && (page->name == "OptionRoot" || page->name == "MonitorRoot") ? page : nullptr;
    }
    // Keep the other rows in the page for its scripts. The VBox packs only the visible rows.
    static void tidy_monitor(menu::Runtime& rt, menu::LiveWidget& page) {
        const auto pane = page.child("Pane");
        const auto zoom = pane ? pane->child("Zoom") : nullptr;
        if (!zoom || !pane->child("Distance")) return;
        float removed = 0;
        for (const auto& row : pane->children) {
            if (!row->is("Composite") || row == zoom || row->name == "Title" || row->name == "Distance" || row->name == "Buttons") continue;
            if (rt.focused() && rt.focused()->parent_widget() == row.get()) rt.set_focus(page, zoom->child("slider"));
            if (!row->visible()) continue;
            removed += row->get("h").as_float();
            row->set_property("visible", script::Value::integer(0));
        }
        if (removed > 0) {
            pane->set("h", script::Value::number(pane->get("h").as_float() - removed));
            pane->set("y", script::Value::number(pane->get("y").as_float() + removed / 2));
        }
    }
    // A tile's picture ("image/option/Screen.png"); "" for a section's header.
    static std::string picture_of(const menu::LiveWidget& tile) {
        const std::shared_ptr<menu::LiveWidget> picture = tile.child("bg");
        return picture ? picture->data.text("image_path") : std::string();
    }
    // Which of ours a tile of the page becomes, by the picture it comes with.
    static Tile tile_of(std::string_view picture) {
        const std::string_view name = picture.substr(picture.rfind('/') + 1); // (image/option/JP/Controller.png)
        constexpr std::pair<std::string_view, Tile> kTiles[] = {
            {"Screen.png", Tile::Graphics},   {"Controller.png", Tile::Controller}, {"DS2_port0.png", Tile::Keyboard}, {"DS2_port1.png", Tile::Player2},
            {"CTR_port0.png", Tile::Audio},   {"CTR_port1.png", Tile::Views},    {"CGR_port0.png", Tile::Saves},
            {"CGR_port1.png", Tile::Touch},   {"Steering.png", Tile::Wheel},    {"JGR_port0.png", Tile::Rspec},
            {"JGR_port1.png", Tile::Hud},
        };
        for (const auto& [start, tile] : kTiles)
            if (name == start) return tile;
        return Tile::None;
    }
    // The controller tiles: each port's DUALSHOCK 2 and wheels (Driving Force Pro, GT FORCE, Driving Force), Steering.
    static bool folded(std::string_view picture) {
        const std::string_view name = picture.substr(picture.rfind('/') + 1);
        for (const std::string_view start : {"DS2_port", "CTR_port", "CGR_port", "JGR_port"})
            if (name.substr(0, start.size()) == start) return true;
        return name == "Steering.png";
    }
    Tile focused_tile(menu::Runtime& rt) const {
        const menu::LiveWidget* page = options_page(rt);
        const menu::LiveWidget* f = page && page == tidied_page_.lock().get() ? rt.focused() : nullptr;
        return f ? ours(*f) : Tile::None;
    }

    std::weak_ptr<menu::LiveWidget> tidied_page_;
    std::map<std::string, Tile> ours_; // (tidied_page_'s, by the widgets' names)
    Tile last_ = Tile::None;           // the tile the line of help is about
    std::optional<Grid> grid_; // (tidied_page_'s)
};

// The page a tile opens, with the menus' sound of it.
inline std::unique_ptr<Screen> open_options_tile(App& app, OptionsTiles::Tile tile, menu::GameState& game) {
    using Tile = OptionsTiles::Tile;
    if (audio::AppSound* sound = app.sound()) sound->menu().play("ok");
    switch (tile) {
    case Tile::Touch: return make_controls_screen(app, 0, true, ControlsSection::Touch, running_game_options(game), true);
    case Tile::Controller: return make_controls_screen(app, 0, true, ControlsSection::Pad, running_game_options(game), true);
    case Tile::Keyboard: return make_controls_screen(app, 0, true, ControlsSection::Keyboard, running_game_options(game), true);
    case Tile::Wheel: return make_controls_screen(app, 0, true, ControlsSection::Wheel, running_game_options(game), true);
    case Tile::Player2: return make_controls_screen(app, 1, true, ControlsSection::Pad, running_game_options(game));
    case Tile::Hud: return make_hud_editor_screen();
    case Tile::Audio: return make_options_page(app, kAudioPage);
    case Tile::Views: return make_options_page(app, kViewsPage);
    case Tile::Saves: return make_options_page(app, kDiscPage);
    default: return make_options_page(app, kDisplayPage);
    }
}

} // namespace gt4r
