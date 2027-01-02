// The home screen with a disc open, and its Developer tools: the cars and courses by name, the menu
// pages, the asset browser.

#include "gt4r/app/app.h"
#include "gt4r/app/campaign_session.h"
#include "gt4r/app/screen_campaign_creator.h"
#include "gt4r/app/suspend_resume.h"
#include "gt4r/settings/wheel_choice.h"
#include "gt4r/app/screen_saves.h"
#include "app/launcher.h"
#include "gt4r/app/updates.h"
#include "gt4r/save/save_library.h"
#include "gt4r/app/mod_store.h"
#include "gt4r/app/page.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/race/suspend_ux.h"

#include "base/log.h"
#include "disc/disc.h"
#include "gt4r/formats/course/course_file.h"
#include "gt4r/formats/model/car_model.h"
#include "gt4r/formats/model/mdls.h"
#include "gt4r/menu/project.h"
#include "gt4r/menu/rspec_page.h"
#include "gt4r/net/identity.h"
#include "gt4r_version.h"

#include <algorithm>

namespace gt4r {

namespace {

// The 3D viewer over the database's cars: each car's showroom model (car/menu/<model>), else its
// race model (car/lod/<model>).
std::unique_ptr<Screen> make_cars_screen(App& app) {
    std::vector<db::CarEntry> cars = app.db()->cars();
    std::vector<std::string> items;
    for (const db::CarEntry& c : cars) items.push_back(c.name.empty() ? c.label : c.name);
    return make_model_viewer("Cars", std::move(items), [cars](App& a, size_t i) {
        const db::CarEntry& c = cars[i];
        // The showroom model (its paints inside), else the race model with its paint file.
        for (const char* folder : {"car/menu/", "car/lod/"}) {
            const std::optional<Bytes> data = a.vfs()->read(folder + c.model);
            if (!data || !car::CarFile::is_car(*data)) continue;
            const std::optional<Bytes> pat = a.vfs()->read(folder + c.model + ".pat");
            db::SpecDb::WheelLayout l;
            car::Wheels w;
            if (a.db()->car_wheels(c.label, l)) {
                w.wheelbase = l.wheelbase;
                for (int k = 0; k < 2; ++k) w.outer_width[k] = l.outer_width[k], w.tire_diameter[k] = l.tire_diameter[k], w.tire_width[k] = l.tire_width[k];
            }
            return car::build_car(*data, pat ? ByteSpan(*pat) : ByteSpan{}, &w, car::Options{}, c.label);
        }
        throw FormatError("This car has no model on the disc (" + c.model + ").");
    });
}

// The same over the courses that have a file (crs/<label>).
std::unique_ptr<Screen> make_courses_screen(App& app) {
    std::vector<db::CourseEntry> courses;
    for (db::CourseEntry& c : app.db()->courses())
        if (app.vfs()->exists("crs/" + c.label)) courses.push_back(std::move(c));
    std::vector<std::string> items;
    for (const db::CourseEntry& c : courses) items.push_back(c.name.empty() || c.name == c.label ? c.label : c.name + "  (" + c.label + ")");
    return make_model_viewer("Courses", std::move(items), [courses](App& a, size_t i) {
        const std::optional<Bytes> data = a.vfs()->read("crs/" + courses[i].label);
        if (!data) throw FormatError("Could not read crs/" + courses[i].label);
        course::ModelOptions o;
        o.sky = true;
        return course::build_course_model(*data, o, courses[i].label);
    });
}

// The home screen, GT4 R-Spec's own menu (developer_ false): the game, Quick race, Online battle, its saves, the settings, the controls, the mods, the
// save editor, the disc library, Quit; Developer tools (developer_ true): the disc's cars, courses and
// menu pages, the asset browser and a race set up by hand.
using gt3r::Launcher;
using gt3r::MenuIcon;

class HubScreen : public Screen {
public:
    explicit HubScreen(bool developer) : developer_(developer) {}

    bool menu_input_any_device() const override { return true; } // (a way to Settings whatever the controllers are set to)
    bool update_prompts() const override { return true; }      // (the update dialog at startup: app/updates.h)
    bool landscape_ui() const override { return !NativePage::on(); }
    void cancel_contact() override { home_.cancel(); }
    bool follows_aspect() const override { return NativePage::on(); }
    gt3r::TouchLayout touch_layout() const override { return NativePage::touch_layout(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }

    void update(App& app, double dt) override {
        // (The suspended races' files looked at twice a second, and at once when this page is back.)
        const Uint64 now = SDL_GetTicks();
        std::string stamp = suspend_stamp_;
        if (disc_ != app.disc() || now - suspend_seen_ > 400 || now >= suspend_next_) {
            stamp = !developer_ && app.disc() ? suspend_saves_of(app).stamp() : std::string();
            suspend_next_ = now + 500;
        }
        suspend_seen_ = now;
        if (!developer_) mod_store().may_install();
        const std::string store_note = developer_ ? std::string() : mod_store().note(app);
        if (items_.empty() || disc_ != app.disc() || stamp != suspend_stamp_ || store_note != store_note_) {
            store_note_ = store_note;
            suspend_stamp_ = stamp;
            build(app);
        }
        if (NativePage::ready(app)) {
            const int press = developer_ ? native_list(app, dt) : native_menu(app, dt);
            if (NativePage::on()) {
                if (press >= 0) open(app, press);
                return;
            }
        }
        fill_home(app);
        const int action = home_.update(app.menu(), app.pointer(), dt);
        if (action == Launcher::kUpdates) updates().open_dialog();
        else if (action == Launcher::kDisc) open(app, 25);
        else if (action == Launcher::kBack) open(app, 24);
        else if (action == Launcher::kQuit) open(app, 4);
        else if (action != Launcher::kNone) open(app, action);
    }

    void render(App& app, Ui& ui) override {
        if (NativePage::on()) return native_.render(app, ui);
        if (items_.empty()) build(app);
        fill_home(app);
        home_.render(ui);
    }

private:
    // Does what an item says.
    void open(App& app, int action) {
        try {
            switch (action) {
            case 0: app.push(make_cars_screen(app)); break;
            case 1: app.push(make_courses_screen(app)); break;
            case 2: app.push(make_browser_screen()); break;
            case 29: app.push(make_wheel_choice_screen()); break;
            case 31: { // Resolution beside the frame rate: on / off
                settings::Video v = app.video();
                v.fps_resolution = !v.fps_resolution;
                app.set_video(v);
                break;
            }
            case 3: app.show_open_dialog(); break;
            case 5: app.push(make_menu_viewer(app)); break;
            case 6: app.push(make_race_screen(app)); break;
            case 7: app.push(make_game_screen(app)); break;
            case 33: app.push(make_game_screen_at(app, app.left_game_at())); break;
            case 32: app.push(make_suspended_screen(app)); break;
            case 26: app.push(make_quick_race_screen(app)); break;
            case 30: app.push(make_event_creator_screen(app)); break;
            case 35: app.push(make_campaign_creator_screen(app)); break;
            case 34: app.push(make_achievements_screen()); break;
            case 28: app.push(make_online_game_screen(app)); break;
            case 8: app.push(make_controls_screen(app)); break;
            case 9: app.push(make_saves_screen(app)); break;
            case 22: app.push(make_save_editor(app)); break;
            case 27: app.push(make_database_screen(app)); break;
            case 20: app.push(make_settings_screen(app)); break;
            case 21: app.push(make_settings_screen(app, kModsPage)); break;
            case 36: app.push(make_store_screen(app)); break;
            case 23: app.push(make_hub_screen(true)); break;
            case 25: app.push(make_settings_screen(app, kDiscPage)); break;
            case 24: app.pop(); return;
            default: app.quit(); break;
            }
            error_.clear();
            items_.clear(); // (the notes as they are when this page is back)
        } catch (const std::exception& e) {
            error_ = e.what();
            LOG_WARN("Home screen: %s", e.what());
        }
    }

    // ---- The game's own pages (app/rspec_face.h): what was chosen, -1 nothing.

    // The home screen as the Options' first page: a tile for each item, in three groups.
    int native_menu(App& app, double dt) {
        struct Tile {
            int action, group;
            const char* icon; // a picture of the disc's
            int width = 99;   // drawn 45 high, as Options' own are; the home map's are taller pictures
        };
        static constexpr Tile kTiles[] = {
            {7, 0, "image/option/Misc.png"},           {32, 0, "image/option/Steering.png"},   {26, 0, "image/option/Race.png"},
            {30, 0, "image/gtmode/home/diary.png", 48},    {28, 0, "image/option/Language.png"},       {9, 1, "image/gtmode/home/save.png", 49},
            {22, 1, "image/gtmode/home/status.png", 45},   {27, 1, "image/gtmode/home/garage.png", 48},    {25, 1, "image/gtmode/home/trade.png", 49},
            {20, 2, "image/gtmode/home/option.png", 48}, {8, 2, "image/option/JP/Controller.png"}, {21, 2, "image/gtmode/home/oil_icon.png", 26},
            {23, 2, "image/option/Unit.png"},          {35, 1, "image/gtmode/home/diary.png", 48},    {34, 2, "image/option/Screen.png"},
            {36, 2, "image/gtmode/home/album.png"},
        };
        const DiscInfo& d = app.disc()->info();
        menu::LobbyView v;
        v.text["page"] = "menu", v.text["place"] = "menu";
        v.text["title"] = "R-Spec Menu", v.text["version"] = "GT4 R-Spec " GT4R_VERSION, v.text["disc"] = d.description;
        v.text["group0"] = "Race", v.text["group1"] = "Garage & saved games", v.text["group2"] = "Setup";
        menu::LobbyRows groups[3];
        std::vector<int> actions[3];
        for (const Item& item : items_) {
            if (item.action == 4) {
                v.number["exit"] = 1, v.text["exit_tip"] = "Exit Game";
                continue;
            }
            if (item.action == 33) {
                if (app.menu().pressed(PadButton::Triangle)) return 33;
                v.number["back"] = 1, v.text["back_tip"] = "Go Back";
                continue;
            }
            for (const Tile& t : kTiles) {
                if (t.action != item.action) continue;
                menu::LobbyRow& r = groups[t.group].emplace_back();
                // (the store's word on the tile itself: that there are updates is seen without going there)
                r.label = item.action == 36 && !item.note.empty() ? (item.note[0] <= '9' ? "Mod store: " : "") + item.note : item.label, r.image = t.icon, r.state = t.width;
                if (item.action == 34) r.label = "Retro Achievements"; // (two lines: one word is wider than a tile)
                r.note = (item.note.empty() ? std::string() : item.note + ".   ") + item.help;
                if (item.action == 7) r.note += "   " + plain_prompts(way_back(app));
                if (item.action == 25) r.note = disc_line(d) + ".   " + r.note;
                actions[t.group].push_back(item.action);
            }
        }
        for (int g = 0; g < 3; ++g) v.list("tiles" + std::to_string(g), std::move(groups[g]));
        const std::string error = !error_.empty() ? error_ : !app.last_error().empty() ? app.last_error() : d.problem;
        v.text["message"] = error, v.number["message_bad"] = 1;
        for (const RspecFace::Act& a : native_.update(app, dt, std::move(v))) {
            if (a.verb == "exit") return 4;
            if (a.verb == "return") return 33;
            const int g = a.list.size() == 6 && a.list.rfind("tiles", 0) == 0 ? a.list[5] - '0' : -1;
            if (g >= 0 && g < 3 && a.index >= 0 && size_t(a.index) < actions[g].size()) return actions[g][size_t(a.index)];
        }
        return -1;
    }

    // Developer tools as a page of rows.
    int native_list(App& app, double dt) {
        int chosen = -1;
        rows_.rows.clear();
        for (const Item& item : items_) {
            if (item.action == 24) continue; // (the page has its own way back)
            const auto choose = [&chosen, action = item.action] { chosen = action; };
            PageRow& r = item.action == 31 ? rows_.choice(item.label, {"Off", "On"}, item.note == "On", [choose](size_t) { choose(); })
                                           : rows_.action(item.label, item.note, "open", choose);
            r.help = item.help;
        }
        NativePage::Look look;
        look.place = "developer", look.title = "Developer Tools", look.window = "The disc's cars, courses, pages and files", look.side = "GT4 R-Spec " GT4R_VERSION;
        look.message = error_, look.bad = true;
        const NativePage::Did did = native_.update(app, dt, look, rows_);
        rows_.rows.clear();
        return did.back ? 24 : chosen;
    }

    // The campaign the next game goes on with ("": the game's own).
    static std::string playing(App& app) {
        try {
            const std::string active = app.campaigns().libraries().active();
            for (const campaign::Manifest& m : app.campaigns().installed())
                if (!active.empty() && m.id == active) return m.name;
            return active;
        } catch (const std::exception& e) {
            LOG_WARN("Current save: %s", e.what());
            return {};
        }
    }
    static std::string disc_line(const DiscInfo& d) {
        return (d.serial.empty() ? std::string() : d.specii ? d.key : d.key + "  v" + d.version) + (d.verified ? "" : d.modified ? "  (a modified copy)" : "  (not a tested release: some things may not work)");
    }
    // How to come back here from the game.
    static std::string way_back(App& app) {
        if (!rspec_menu_shown(app))
            return "In the game, choose Options, then R-Spec Menu to come back here.";
        if (app.disc()->info().game == Game::Prologue)
            return app.touch_ui() ? "In the game, tap R-Spec on the title to come back here."
                                  : "In the game, press {Select} on the title, or click R-Spec at its top left, to come back here.";
        return app.touch_ui() ? "In the game, tap R-Spec on the title or Gran Turismo mode's map to come back here."
                              : "In the game, press {Select} on the title or Gran Turismo mode's map, or click R-Spec at their top left, to come back here.";
    }

    // The app's own home screen, where the game's page is not to be had (another disc than Spec II): the same items.
    void fill_home(App& app) {
        static constexpr struct { int action, column; MenuIcon icon; } kLook[] = {
            {7, 0, MenuIcon::Play},     {33, 0, MenuIcon::Play},    {32, 0, MenuIcon::Resume},   {26, 0, MenuIcon::Flag},     {28, 0, MenuIcon::Network},
            {30, 0, MenuIcon::Edit},    {35, 0, MenuIcon::Edit},    {27, 0, MenuIcon::Car},      {20, 1, MenuIcon::Settings}, {8, 1, MenuIcon::Controls},
            {21, 1, MenuIcon::Mods},    {36, 1, MenuIcon::Mods},    {9, 1, MenuIcon::Save},     {22, 1, MenuIcon::Edit},     {34, 1, MenuIcon::Trophy},   {23, 1, MenuIcon::Tools},
            {0, 0, MenuIcon::Car},      {5, 0, MenuIcon::Files},    {29, 1, MenuIcon::Settings}, {1, 0, MenuIcon::Flag},      {6, 1, MenuIcon::Timer},
            {2, 1, MenuIcon::Files},    {31, 1, MenuIcon::Settings},
        };
        const DiscInfo& d = app.disc()->info();
        home_.items.clear();
        home_.developer = developer_, home_.quit = false;
        home_.disc = d.description.empty() ? gt3r::short_serial(d.serial) : d.description;
        home_.release = disc_line(d), home_.version = "v" GT4R_VERSION;
        home_.badge = developer_ ? "" : updates().badge_text();
        home_.notice = !error_.empty() ? error_ : !app.last_error().empty() ? app.last_error() : d.problem;
        for (const Item& item : items_) {
            if (item.action == 4) home_.quit = true;
            for (const auto& look : kLook)
                if (look.action == item.action) home_.items.push_back({item.action, item.label, item.note, look.icon, look.column});
        }
    }

    struct Item {
        std::string label, note, help;
        int action;
    };
    void build(App& app) {
        items_.clear();
        disc_ = app.disc();
        if (!developer_) {
            const bool prologue = app.disc()->info().game == Game::Prologue;
            // GT3 Revisited's main menu's order and words for what this app has; Saved games and Controls are this app's own.
            items_.push_back({"Play", "", prologue ? "Gran Turismo 4 Prologue from the start: the opening movie, then the title." : "Gran Turismo 4 from the start: the opening movie, then the title.", 7});
            if (!prologue) {
                const std::vector<race::suspend::SuspendedRun> runs = suspend_saves_of(app).runs(race::suspend::RunList::IncludeOlder);
                if (!runs.empty()) {
                    const bool older = runs.front().older_format();
                    items_.push_back({older ? "Suspended race" : "Resume race", race::suspend::run_title(runs.front()),
                                      older ? "Use the version that saved this race to continue it." : "Continue a suspended race.", 32});
                }
            }
            if (prologue) items_.push_back({"Quick race", "", "Arcade's single race on any of its courses with any of its cars. Nothing is saved to your game.", 26});
            else items_.push_back({"Quick race", "", "Any event of the game with any car: Gran Turismo mode's races, the license tests, the missions and Arcade's single race. Nothing is unlocked and nothing is saved to your game.", 26});
            if (!prologue) items_.push_back({"Event creator", "", "Make your own Gran Turismo mode events: courses, opponents, prizes and a picture for each.", 30});
            if (!prologue)
                items_.push_back({"Campaign creator", "", "Make a career of your own: its halls and events, licenses, missions, dealers and prizes. It is saved as a mod, and started from Saved games.", 35});
            // The online lobby at once, as Arcade's Online Battle opens it (Prologue has none).
            if (net::online_disc(app.disc()->info()))
                items_.push_back({"Online battle", "", "Race over the local network or internet: create a session, join by code, browse public lobbies, or find a LAN lobby.", 28});
            items_.push_back({"Saved games", playing(app), "Your games: load one, start a new one beside the others, delete one, or move one to or from a PlayStation 2 memory card image.", 9});
            items_.push_back({"Settings", "", "Display, sound, both players' controls, views and replays, the disc and the save folder.", 20});
            items_.push_back({"Controls", app.touch_ui() && app.input().device_name(0) == "Keyboard" ? std::string("Touch screen") : app.input().device_name(0), "Which controller drives, the race controls and your own bindings, steering, rumble, triggers and a wheel's force feedback.", 8});
            items_.push_back({"Mods", app.vfs()->mods().empty() ? std::string() : std::to_string(app.vfs()->mods().size()), "Install mods and texture packs, and choose which are used.", 21});
            items_.push_back({"Mod store", store_note_, "Find, install and update other players' cars, courses and texture packs.", 36});
            items_.push_back({"Car database", "", "Every car of the disc: its specifications, power and torque, the tune shops' parts and the events it may enter.", 27});
            items_.push_back({"Save editor", "", "Change a saved game: credits, the garage, licenses, events and more. The save as it was is kept.", 22});
            items_.push_back({"RetroAchievements", app.achievements.signed_in() ? app.achievements.account() : "Sign in",
                              "Earn RetroAchievements while you play, in casual mode. They are off in campaigns of your own.", 34});
            items_.push_back({"Discs...", "", "Your disc library: switch to another disc, or add one.", 25});
            items_.push_back({"Developer tools", "", "Viewers for the disc's cars, courses, menu pages and files, and a race set up by hand.", 23});
            if (!app.left_game_at().empty())
                items_.push_back({"Go back", "", app.left_game_at().rfind("option", 0) == 0 ? "Back to the Options." : app.left_game_at() == "gtmode" ? "Back to Gran Turismo mode's map." : "Back to the game's title.", 33});
#if !defined(SDL_PLATFORM_IOS) // (iOS apps do not quit themselves: the app switcher closes them)
            items_.push_back({"Quit", "", "Leave GT4 R-Spec.", 4});
#endif
            return;
        }
        size_t cars = 0, courses = 0;
        try {
            if (db::SpecDb* sdb = app.db()) {
                cars = sdb->cars().size();
                for (const db::CourseEntry& c : sdb->courses()) courses += app.vfs()->exists("crs/" + c.label);
            }
        } catch (const std::exception& e) {
            error_ = e.what();
        }
        if (cars) items_.push_back({"Cars", std::to_string(cars), "Every car of the disc in 3D, with its paints.", 0});
        if (courses) items_.push_back({"Courses", std::to_string(courses), "Every course of the disc in 3D.", 1});
        if (cars && courses && app.gpu()) items_.push_back({"Drive", "", "A race set up by hand: any course, any car, the computer's cars, the view.", 6});
        if (const size_t menus = menu::list_projects([&app](const std::string& f) { return app.vfs()->list_dir(f); }).size())
            items_.push_back({"Menu pages", std::to_string(menus) + " projects", "The game's menu projects, one at a time, with what their scripts do.", 5});
        items_.push_back({"Asset browser", std::to_string(app.disc()->files().size()) + " files", "The disc's files: pictures, models, sounds and tables.", 2});
        if (cars) {
            const size_t own = settings::load_wheel_choice(app.save_dir()).size();
            items_.push_back({"Car wheel texture choice", own ? std::to_string(own) + " kept" : std::string(),
                              "The cars whose showroom wheels keep their own texture in races; every other car's takes its race wheel's colors.", 29});
        }
        items_.push_back({"Resolution beside the frame rate", app.video().fps_resolution ? "On" : "Off",
                          "The frame rate counter (Settings > Display) shows the 3D resolution too: the dynamic resolution's now, or the 3D resolution's.", 31});
        items_.push_back({"Back", "", "Back to the home screen.", 24});
    }
    bool developer_ = false;
    std::vector<Item> items_;
    const Disc* disc_ = nullptr;
    std::string suspend_stamp_, store_note_;
    Uint64 suspend_seen_ = 0, suspend_next_ = 0; // (ms: the last update, and when the files are looked at again)
    Launcher home_;
    NativePage native_;
    PageRows rows_; // (Developer tools on the game's page)
    std::string error_;
};

} // namespace

std::unique_ptr<Screen> make_hub_screen(bool developer) { return std::make_unique<HubScreen>(developer); }

} // namespace gt4r
