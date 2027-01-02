#include "gt4r/app/lobby_game_pages.h"

#include "gt4r/app/game_area.h"
#include "gt4r/app/sixtieths.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/menu/game_settings.h"
#include "gt4r/save/host_files.h"

#include "base/log.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace gt4r {

namespace {
using menu::LiveWidget;
using script::Args;
using script::Module;
using script::Value;
using script::Vm;

const Disc* failed_disc = nullptr; // the disc whose pages could not be shown (until another is opened)

constexpr const char* kLists = "_carlist";
constexpr const char* kPavedCourse = "tsukuba"; // (the lobby has its own rule of which car races where: Arcade's for dirt is not asked)
constexpr int kDealtWith = 2;                    // what an event's function answers when nothing else is to have it

std::shared_ptr<LiveWidget> widget(const std::shared_ptr<LiveWidget>& from, std::initializer_list<const char*> path) {
    std::shared_ptr<LiveWidget> w = from;
    for (const char* name : path)
        if (w) w = w->child(name);
    return w;
}
void set_text(const std::shared_ptr<LiveWidget>& w, const char* text) {
    if (w && w->get("text").to_string() != text) w->set("text", Value::string(text));
}
} // namespace

bool LobbyGamePages::wanted(App& app) {
    const char* e = std::getenv("GT4R_LOBBY_ARCADE");
    return !(e && *e == '0') && app.disc() && app.disc()->info().specii && app.db() && app.vfs() && failed_disc != app.disc();
}

LobbyGamePages::LobbyGamePages(App& app, Options options) : o_(std::move(options)) {
    try {
        gt3r::Vfs* vfs = app.vfs();
        // (menus_config names no data folder: nothing of the player's is written)
        menus_ = std::make_unique<menu::Runtime>([vfs](const std::string& path) { return vfs->read(path); }, menus_config(app, "arcade"));
        // Only the effects: the menus under this page keep their music.
        menus_->on_sound = [&app](const menu::SoundCall& call) {
            if (call.object != "sound" || call.method != "play" || call.args.empty()) return;
            if (audio::AppSound* sound = app.sound()) sound->menu().play(call.args[0].to_string());
        };
        painter_ = make_menu_painter(app); // (it measures the texts: before the project)
        // The movies behind the course pages, without their sound: the menus' music goes on.
        movies_ = std::make_unique<MenuMovies>(app.renderer(), *vfs, app.audio().output_device_id(), 0.0f);
        movies_->on_event = [this](LiveWidget& face, const std::string& function) {
            auto e = std::make_shared<menu::Object>("MScriptEvent");
            e->set("module", menu::widget_value(face.self()));
            e->set("function", Value::string(function));
            menus_->push_event(menu::object_value(e));
        };
        movies_->course_art = [&app] { return app.course_art(); };
        movies_->expand_alpha = [this] { return menus_->movie_expand_alpha; };
        painter_->movie = [this](const LiveWidget& face, const SDL_FRect& dst, float opacity) { movies_->draw(face, dst, opacity); };
        menus_->boot();
        if (const Value root = menus_->vm().lookup("MpegRoot"); root.kind == script::Kind::String) movies_->set_root(root.as_string());
        menu::GameState& g = menus_->game();
        if (const std::optional<std::string> t = host::read_text(app.save_dir() + "gt4r-options.txt")) g.options_from_text(*t);
        // Arcade opens at the page it was left on, in the mode its menu stack names. A time trial lists every course and lets
        // every car in (a single race has some of neither).
        g.major_menu_project = "arcade", g.major_menu_page = o_.kind == Kind::Course ? "CategoryRoot" : "MakerRoot";
        g.menu_stack = {"TimeTrial"};
        g.favorite_cars = o_.favorites;
        menus_->arcade_liveries = false; // (the others would see the paint alone)
        menus_->on_project_loaded = [this] { hook(*menus_); };
        menus_->beside = game_area::menu_side();
        menus_->start_project("arcade");
        dress(*menus_);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    check(app);
}

LobbyGamePages::~LobbyGamePages() = default;

const std::vector<std::string>& LobbyGamePages::favorites() const {
    static const std::vector<std::string> none;
    return menus_ ? menus_->game().favorite_cars : none;
}

bool LobbyGamePages::raced(const std::string& label) const { return o_.courses.count(label) || o_.courses.count("_" + label); }

// The project's script has run, none of its functions yet: where a choice or a way back would go on in Arcade, the lobby is told.
void LobbyGamePages::hook(menu::Runtime& rt) {
    Vm& vm = rt.vm();
    const auto module = [&](const std::string& path) {
        std::shared_ptr<Module> m = vm.lookup("ArcadeProject::" + path).as<Module>();
        if (!m) throw script::ScriptError("the arcade project has no " + path);
        return m;
    };
    const auto answer = [&](const std::string& path, const char* name, std::function<void(Vm&)> then) {
        module(path)->define(name, Vm::native(std::string("lobby ") + name, [this, then = std::move(then)](Vm& v, const Value&, Args) {
            if (result_ == Result::None) then(v);
            return Value::integer(kDealtWith);
        }));
    };
    const auto leave = [this, &rt](Vm&) { rt.sound("sound", "play", Args(std::vector<Value>{Value::string("cancel")})), result_ = Result::Cancelled; };

    if (o_.kind == Kind::Course) {
        // Only the courses the lobby races, and none left out unsaid.
        const std::shared_ptr<Module> data = module("CourseData");
        std::set<std::string> shown;
        for (const char* name : {"real_crslist", "city_crslist", "road_crslist", "dirt_crslist"}) {
            const auto list = data->members.find(name);
            std::vector<Value>* courses = list == data->members.end() ? nullptr : list->second->value.items();
            if (!courses) throw script::ScriptError(std::string("the arcade project has no ") + name);
            std::erase_if(*courses, [&](const Value& c) { return !raced(vm.attribute(c, "code").as_string()); });
            for (const Value& c : *courses) {
                const std::string code = vm.attribute(c, "code").as_string();
                shown.insert(code);
                if (vm.attribute(c, "has_reverse").truthy()) shown.insert("r_" + code);
            }
        }
        // Arcade leaves some of the disc's out (Las Vegas, the gymkhana): they join the end of the original circuits.
        std::vector<Value>* originals = data->find("road_crslist")->value.items();
        for (const std::string& label : o_.courses) {
            const std::string code = label.starts_with("_") ? label.substr(1) : label;
            if (shown.count(label) || shown.count(code)) continue;
            const std::shared_ptr<script::Variable> entry = data->find(code);
            if (entry && entry->value.kind == script::Kind::Object) originals->push_back(entry->value);
            else LOG_INFO("Online: %s is only on the lobby's list of courses", label.c_str());
        }
        answer("CategoryRoot", "onCancel", leave);
        answer("CourseRoot", "goNext", [this](Vm& v) {
            course_ = v.lookup("ArcadeProject::CourseRoot::current_crs").as_string();
            result_ = course_.empty() ? Result::Cancelled : Result::Course;
        });
        return;
    }
    answer("MakerRoot", "onCancel", leave);
    answer("HistoryRoot", "onCancel", leave);
    answer("SettingPopup", "open", [this](Vm& v) { // (after the car and its color)
        car_.label = v.call(v.lookup("ArcadeProject::CarRoot::getCurrentCar"), {}).as_string();
        car_.paint = int(v.call(v.lookup("ArcadeProject::CarRoot::getCurrentColor"), {}).as_float());
        result_ = car_.label.empty() ? Result::Cancelled : Result::Car;
    });
    answer("MakerRoot::Tab2p::Slot2", "onActivate", [this, &rt](Vm&) {
        rt.sound("sound", "play", Args(std::vector<Value>{Value::string("ok")}));
        result_ = Result::Lists;
    });
    // The tabs are the two player battle's, which are one more: its first garage's is By Era here, its second's the lobby's lists.
    const std::shared_ptr<Module> era = module("MakerRoot::Tab::History"), slot = module("MakerRoot::Tab2p::Slot1");
    for (const char* name : {"onActivate", "onFocusEnter"})
        if (const auto f = era->members.find(name); f != era->members.end()) slot->define(name, f->second->value);

    module("CourseRoot")->define("current_crs", Value::string(kPavedCourse));
    // The makers' lists with the cars the host lets race: a maker without one is not on the page.
    std::string maker;
    const std::shared_ptr<Module> lists = module("CarData");
    for (const auto& [name, list] : lists->members) {
        std::vector<Value>* cars = name.ends_with(kLists) ? list->value.items() : nullptr;
        if (!cars) continue;
        std::erase_if(*cars, [this](const Value& car) { return !o_.cars.count(car.as_string()); });
    }
    for (const auto& [nation, makers] : module("MakerData")->members)
        if (const std::vector<Value>* of = makers->value.items())
            for (const Value& m : *of)
                if (const auto list = lists->members.find(m.as_string() + kLists); list != lists->members.end())
                    if (const std::vector<Value>* cars = list->second->value.items())
                        for (const Value& car : *cars)
                            if (car.as_string() == o_.car.label) maker = m.as_string();
    if (!maker.empty()) module("MakerRoot")->define("selected_name", Value::string(maker)); // (the cursor opens on it)
}

// What the pages say of themselves, as each opens.
void LobbyGamePages::dress(menu::Runtime& rt) {
    LiveWidget* page = rt.current_page();
    if (!page) return;
    const std::shared_ptr<LiveWidget> root = page->self();
    if (page->name == "CategoryRoot") set_text(widget(root, {"Pane", "GameName"}), "Course Selection");
    if (page->name != "MakerRoot") return;
    const std::shared_ptr<LiveWidget> tabs = widget(root, {"Tab"}), more = widget(root, {"Tab2p"});
    if (!tabs || !more) return;
    set_text(widget(more, {"Slot1", "label"}), "By Era");
    set_text(widget(more, {"Slot2", "label"}), o_.garage ? "More" : "Search");
    if (tabs->visible()) { // (its script has just opened it)
        tabs->set("visible", Value::integer(0)), more->set("visible", Value::integer(1));
        const LiveWidget* on = rt.focused();
        if (on && on->parent_widget() == tabs.get())
            if (const std::shared_ptr<LiveWidget> to = widget(more, {on->name == "History" ? "Slot1" : "Maker"})) rt.set_focus(*root, to);
    }
    if (const LiveWidget* on = rt.focused(); on && on->name == "Slot2")
        if (const std::shared_ptr<LiveWidget> tip = widget(root, {"ToolTip", "tip"}))
            tip->set("value", Value::string(o_.garage ? "Your garage, a search, recent and favorite cars." : "A search, recent and favorite cars."));
}

void LobbyGamePages::update(App& app, double dt, bool keys) {
    if (!error_.empty() || result_ != Result::None) return;
    try {
        if (keys) {
            const LiveWidget* on = menus_->current_page();
            if (o_.kind == Kind::Course && on && on->name == "CategoryRoot" && app.menu().pressed(PadButton::Select)) {
                result_ = Result::Lists;
                return;
            }
            send_lobby_keys(*menus_, app.menu());
            painter_->pointer(app, *menus_);
        }
        time_ += dt;
        const menu::Runtime::Pad pad = menu_runtime_pad(keys ? app.menu_pad() : gt3r::PadState{});
        for (int steps = take_sixtieths(time_); steps > 0 && result_ == Result::None; --steps) {
            menus_->set_pad(pad), menus_->update();
            if (menus_->finished()) result_ = Result::Cancelled;
            else dress(*menus_);
        }
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    check(app);
}

void LobbyGamePages::render(App&, Ui& ui) {
    ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0});
    if (!menus_ || !painter_) return;
    const float scale = float(Ui::kHeight) / 480.0f, x = (ui.width() - 640 * scale) / 2;
    movies_->begin_frame();
    painter_->draw(*menus_, x, scale);
    movies_->end_frame();
    if (const float cover = menus_->fade_cover(); cover > 0) ui.fill(0, 0, ui.width(), float(Ui::kHeight), Color{0, 0, 0, u8(std::clamp(cover, 0.0f, 1.0f) * 255.0f)});
}

void LobbyGamePages::check(App& app) {
    if (menus_ && result_ == Result::None)
        for (const std::string& line : menus_->log())
            if (error_.empty() && (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos)) error_ = line;
    if (error_.empty()) return;
    LOG_WARN("Online: the game's own selection pages cannot be shown (%s): the lobby's lists are", error_.c_str());
    failed_disc = app.disc();
}

} // namespace gt4r
