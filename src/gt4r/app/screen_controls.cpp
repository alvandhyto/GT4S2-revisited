// A player's controls, a page for each kind of device: Controller (which one drives, steering, vibration, triggers), Keyboard
// (and the mouse), Touch (phones and tablets, player 1) and Wheel (force feedback, clutch and shifter). What the race controls and
// the menu buttons are bound to lies one step further in each, with that kind of device's inputs only. The game's Options pages
// for these (the button configurations, Vibration, Steering) show only a way here; what they set is shown and set here, in the
// game's own options (app/game_options.h). Ours are kept in config.ini.

#include "gt4r/app/app.h"
#include "gt4r/app/controls_rows.h"
#include "gt4r/app/game_options.h"
#include "gt4r/app/page.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/app/settings_help.h"
#include "gt4r/input/player_controls.h"
#include "platform/render_scale.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>

namespace gt4r {

namespace {

using gt3r::PadTarget;

std::string percent(float v) { return std::to_string(int(std::lround(v * 100))) + "%"; }

class ControlsScreen : public Screen {
public:
    ControlsScreen(App& app, int player, bool to_game, ControlsSection section, std::shared_ptr<GameOptions> options, bool alone)
        : player_(player), to_game_(to_game), alone_(alone), options_(options ? std::move(options) : saved_game_options(app)),
          wheel_(input::WheelSettings::load(app.config())) {
        if (app.touch_ui() && player == 0) pages_ = {kTouch, kPad, kKeyboard, kWheel};
        const gt3r::InputManager& in = app.input();
        switch (section) {
        case ControlsSection::Wheel: page_ = kWheel; break;
        case ControlsSection::Keyboard: page_ = kKeyboard; break;
        case ControlsSection::Touch: page_ = kTouch; break;
        case ControlsSection::Top: // (the device in use)
            page_ = in.wheel_steering(player) ? kWheel : in.kind(player) != gt3r::DeviceKind::Keyboard ? kPad : pages_[0] == kTouch ? kTouch : kKeyboard;
            break;
        case ControlsSection::Steering: page_ = in.wheel_steering(player) ? kWheel : kPad; break;
        default: page_ = kPad; break;
        }
        if (std::find(pages_.begin(), pages_.end(), page_) == pages_.end()) page_ = kPad;
        first_row_ = section == ControlsSection::Rumble ? "Rumble" : section == ControlsSection::Steering ? "Active steering" : "";
    }

    // (a wrong choice of device can be taken back with any other)
    bool landscape_ui() const override { return !NativePage::on(); }
    bool menu_input_any_device() const override { return true; }
    bool follows_aspect() const override { return NativePage::on(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }

    // (while an input is waited for a tap leaves it as it is)
    gt3r::TouchLayout touch_layout() const override { return capturing_ ? gt3r::TouchLayout::None : NativePage::touch_layout(); }

    void update(App& app, double dt) override {
        now_ = input::read_player(app.input(), player_, wheel_, stick_wheel_, float(dt));
        gt3r::InputManager& in = app.input();
        if (note_left_ > 0 && (note_left_ -= dt) <= 0) note_.clear();
        if (test_left_ > 0) { // the motors' test
            test_left_ -= dt;
            in.set_rumble(player_, test_left_ > 0 ? gt3r::PadRumble{160, 160} : gt3r::PadRumble{});
        }
        NativePage::ready(app);
        if (capturing_) {
            capture(app, dt);
            build(app);
            if (NativePage::on()) native_.update(app, dt, look(app), rows_, false);
            return;
        }
        const MenuInput& m = app.menu();
        if (question_.open()) { // (the game's dialog, over its page)
            question_.update(app, dt);
            build(app);
            if (NativePage::on()) native_.update(app, dt, look(app), rows_, false);
            return;
        }
        if (confirm_.open()) return confirm_.update(app, dt);
        build(app);
        if (rows_.choosing()) {
            if (rows_.update(app).changed) changed_ = true;
            return build(app);
        }
        meters_.tick(dt);
        for (const auto& a : app.pointer()) meters_.input(a);
        // Opened from one of the game's pages: its part selected.
        if (const std::string first = std::exchange(first_row_, std::string()); !first.empty())
            for (size_t i = 0; i < rows_.rows.size(); ++i)
                if (rows_.rows[i].label == first) {
                    rows_.selected = int(i);
                    break;
                }
        if (NativePage::on()) {
            const NativePage::Did did = native_.update(app, dt, look(app), rows_);
            if (NativePage::on()) {
                if (did.back) return back(app);
                if (did.tab >= 0 && did.tab < int(pages_.size()) && tabs_shown()) return turn_to(app, did.tab);
                if (did.select && selected_binding()) clear_selected();
                changed_ = changed_ || did.changed;
                return build(app);
            }
        }
        if (m.pressed(PadButton::Triangle)) return back(app);
        if (tabs_shown() && (m.pressed(PadButton::L1) || m.pressed(PadButton::R1)))
            return turn_to(app, (tab() + (m.pressed(PadButton::R1) ? 1 : int(pages_.size()) - 1)) % int(pages_.size()));
        if (m.pressed(PadButton::Select) && selected_binding()) clear_selected();
        else if (rows_.update(app).changed) changed_ = true;
        build(app);
    }

    // Delete clears the highlighted binding, as Select does (no menu button is the Delete key).
    // Escape can arrive before InputManager starts capture. Android Back
    // is handled by the app, or by the menu while waiting for release.
    void on_event(App& app, const SDL_Event& e) override {
        if (releasing_ && e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) return end_capture(app);
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_DELETE && !e.key.repeat && !capturing_ && !confirm_.open() && !rows_.choosing() && !question_.open() && selected_binding())
            clear_selected();
    }

    void render(App& app, Ui& ui) override {
        if (NativePage::on()) {
            native_.render(app, ui);
            if (question_.open()) question_.render(ui);
            return;
        }
        gt3r::InputManager& in = app.input();
        page_header(app, ui, "Player " + std::to_string(player_ + 1) + " controls  >  " + window_name(), in.device_name(player_), to_game_ && !alone_ && list_ == List::None ? "Back to game" : "Back");
        const auto& p = ui.palette();
        auto area = gt3r::menu_body(ui);
        const float width = std::clamp(area.w * 0.30f, 152.0f, 280.0f);
        const gt3r::UiRect side{area.right() - width, area.y, width, area.h};
        area.w -= width;
        rows_.render(ui, area);
        {
            gt3r::MenuClip clip(ui, side);
            // What the race would be given now.
            const input::RaceInput& now = now_;
            const sim::rules::PadFrame& f = now.frame;
            const float x = side.x + 14, w = side.w - 28;
            const float top = side.y + 8 - meters_.offset();
            ui.label({x, top, w, 25}, "Live input", 18, p.bright, 0, gt3r::FontFace::Title);
            const auto bar = [&](float y, const char* name, float v, bool center) {
                y = top + (y - 50) * 1.16f + 32;
                ui.label({x, y, w, 16}, name, 15, p.ink);
                ui.fill(x, y + 19, w, 5, p.panel);
                if (center) ui.fill(x + w / 2 + std::min(0.0f, v) * w / 2, y + 19, std::fabs(v) * w / 2, 5, p.bright);
                else ui.fill(x, y + 19, v * w, 5, p.bright);
            };
            const auto pedal = [](bool analog, int v) { return analog ? float(v) / 4096.0f : v ? 1.0f : 0.0f; };
            const float steer = f.flags & 1 ? -float(f.steer) / 4096.0f : f.steer > 0 ? -1.0f : f.steer < 0 ? 1.0f : 0.0f;
            bar(50, "Steering", steer, true);
            bar(76, "Accelerator", pedal(f.flags & 2, f.throttle), false);
            bar(102, "Brake", pedal(f.flags & 4, f.brake), false);
            bar(128, "Reverse", pedal(f.flags & 8, f.back), false);
            // A clutch pedal's bar only while one is bound; the lines below move down to make room.
            const float below = now.has_clutch ? 26 : 0;
            if (now.has_clutch) bar(154, "Clutch", float(f.clutch) / 255.0f, false);
            std::string more = std::string("Steered by ") + (f.kind == 6 ? "a wheel, 900 degrees" : f.kind == 4 ? "a wheel, 200 degrees" : f.kind == 2 ? "a stick" : "buttons");
            if (f.shift) more += f.shift > 0 ? ", shift up" : ", shift down";
            if (f.third) more += ", handbrake";
            if (f.nitrous) more += ", nitrous";
            if (now.views & input::RaceInput::kPlayView) more += ", change view";
            if (now.views & (input::RaceInput::kBackView | input::RaceInput::kRearView)) more += ", look back";
            float y = top + 158 + below * 1.16f;
            const auto detail = [&](const std::string& text, Color c) {
                for (const auto& line : Ui::wrap(text, w * Ui::kBodyEm / 14)) {
                    ui.label({x, y, w, 17}, line, 14, c);
                    y += 17;
                }
                y += 6;
            };
            detail(more, p.ink);
            if (!in.wheel_steering(player_) && in.race_uses_menu_pad(player_))
                detail("Editing an original GT4 binding creates a custom race layout.", p.muted);
            for (const std::string* text : {&message_, &note_})
                if (!text->empty()) detail(*text, Color{255,160,147});
            meters_.layout(side, y - top + 12, 24);
            meters_.draw(ui);
        }
        std::string hint = rows_.hint();
        if (selected_binding()) hint += "  {Select|Delete} Clear";
        if (tabs_shown()) hint += "  {L1} {R1} Page";
        ui.footer(hint + (to_game_ && !alone_ && list_ == List::None ? "   {Triangle} Return to game" : "   {Triangle} Back"));
        rows_.overlay(ui);
        if (capturing_) {
            std::string held;
            if (!releasing_ && chord_ >= 0)
                for (const gt3r::InputSource& s : in.chord_so_far()) held += (held.empty() ? "" : " + ") + in.describe(player_, s);
            const auto safe = ui.safe();
            const float w = std::min(safe.w - 24, 400.0f), x = safe.x + (safe.w - w) / 2, y = safe.y + (safe.h - 148) / 2;
            ui.fill(0, 0, ui.width(), ui.height(), Color{0,0,0,170});
            ui.fill(x, y, w, 148, p.panel);
            ui.label({x + 16, y + 6, w - 32, 34}, target_.label, 20, p.bright, 0, gt3r::FontFace::Title);
            const auto remaining = std::to_string(int(std::ceil(std::max(0.0, capture_left_))));
            ui.label({x + 16, y + 40, w - 32, 24}, releasing_ ? "Release all buttons, keys and pedals" : "Press a control  (" + remaining + " s)", 16, p.ink);
            ui.label({x + 16, y + 65, w - 32, 20}, held, 15, p.bright);
            gt3r::menu_button(ui, {x + 12, y + 91, w - 24, 48}, ui.touch() ? "Cancel" : "{Triangle} Cancel");
        }
        if (confirm_.open()) confirm_.render(ui);
    }

private:
    enum Page { kTouch, kPad, kKeyboard, kWheel };
    enum class List { None, Race, Menu, Clutch }; // the bindings, a step further in
    static const char* name_of(Page page) {
        constexpr const char* kNames[] = {"Touch", "Controller", "Keyboard", "Wheel"};
        return kNames[page];
    }
    int tab() const { return int(std::find(pages_.begin(), pages_.end(), page_) - pages_.begin()); }
    bool tabs_shown() const { return !alone_ && list_ == List::None; }
    std::string window_name() const {
        const std::string page = page_ == kKeyboard && !gt3r::platform::is_mobile() ? "Keyboard & Mouse" : page_ == kTouch ? "Touch Screen" : name_of(page_);
        const bool keys = page_ == kKeyboard;
        return page + (list_ == List::Race ? keys ? ": race keys" : ": race buttons" : list_ == List::Menu ? keys ? ": menu keys" : ": menu buttons" : list_ == List::Clutch ? ": clutch and shifter" : "");
    }
    void turn_to(App& app, int tab) {
        page_ = pages_[size_t(tab)], rows_.selected = 0, rows_.scroll.first = 0;
        build(app);
    }
    void open(List list) { list_ = list, list_from_ = rows_.selected, rows_.selected = 0, rows_.scroll.first = 0; }
    // Triangle: from the bindings to their page, at the row they were opened from.
    void back(App& app) {
        if (list_ == List::None) return leave(app);
        list_ = List::None, rows_.selected = std::exchange(list_from_, 0), rows_.scroll.first = 0;
        build(app);
    }
    // What was was changed is kept.
    void leave(App& app) {
        if (changed_) save(app);
        if (const std::string error = options_->close(); !error.empty()) {
            message_ = "Your saved game could not be changed: " + error;
            return;
        }
        app.input().set_rumble(player_, {});
        app.pop();
    }

    // On the game's own page (app/rspec_face.h): what the race reads now is the window's bar, a binding waited for lies over it.
    NativePage::Look look(App& app) {
        gt3r::InputManager& in = app.input();
        NativePage::Look l;
        l.place = "controls/" + std::to_string(player_) + (list_ == List::None ? "" : "/" + std::to_string(int(list_))), l.title = alone_ ? "Options" : "Player " + std::to_string(player_ + 1) + "'s Controls", l.side = alone_ ? "" : in.device_name(player_);
        l.tab = tab();
        if (tabs_shown())
            for (const Page p : pages_) l.tabs.push_back(name_of(p));
        l.window = window_name();
        if (list_ == List::Race || list_ == List::Clutch) l.window = reads();
        l.message = !message_.empty() ? message_ : note_, l.bad = true;
        if (selected_binding()) l.hints.emplace_back("{Select|Delete}", "clear");
        if (capturing_) {
            l.work = releasing_ ? "Let go of every button, key and pedal" : "Press it now   (" + std::to_string(int(std::ceil(std::max(0.0, capture_left_)))) + " s)";
            l.work_title = target_.label, l.work_hint = "Esc, Back or a tap: leave it as it is";
            if (!releasing_ && chord_ >= 0) {
                std::string held;
                for (const gt3r::InputSource& s : in.chord_so_far()) held += (held.empty() ? "" : " + ") + in.describe(player_, s);
                if (!held.empty()) l.work = held;
            }
        }
        return l;
    }

    // What the race would be given now.
    std::string reads() const {
        const input::RaceInput& now = now_;
        const sim::rules::PadFrame& f = now.frame;
        const auto pedal = [](bool analog, int v) { return percent(analog ? float(v) / 4096.0f : v ? 1.0f : 0.0f); };
        const float steer = f.flags & 1 ? -float(f.steer) / 4096.0f : f.steer > 0 ? -1.0f : f.steer < 0 ? 1.0f : 0.0f;
        std::string out = "The race reads:  steering " + (std::fabs(steer) < 0.005f ? std::string("0%") : percent(std::fabs(steer)) + (steer < 0 ? " left" : " right")) + "   accelerator " +
                   pedal(f.flags & 2, f.throttle) + "   brake " + pedal(f.flags & 4, f.brake) + "   reverse " + pedal(f.flags & 8, f.back);
        if (now.has_clutch) out += "   clutch " + percent(float(f.clutch) / 255.0f);
        if (f.shift) out += f.shift > 0 ? "   shift up" : "   shift down";
        if (f.third) out += "   handbrake";
        if (f.nitrous) out += "   nitrous";
        if (now.views & input::RaceInput::kPlayView) out += "   change view";
        if (now.views & (input::RaceInput::kBackView | input::RaceInput::kRearView)) out += "   look back";
        return out;
    }

    struct Binding {
        std::string label;
        PadTarget target;
        bool menu = false;  // the menus' binding, not the race's
        int action = -1;    // a song's control
        bool halves = false; // a whole axis that also lists its halves' inputs (-, +)
    };

    // First waits for every input to be let go, so the press that chose the row is not what it binds (at most 1.5 s: a
    // stick resting off center does not hold it up). Then waits for the input; Esc, Back (InputManager), a tap or a click
    // (a phone has nothing else to press), or 6 s without one leave the binding as it is.
    void capture(App& app, double dt) {
        gt3r::InputManager& in = app.input();
        capture_left_ -= dt;
        const auto& pointer = app.pointer();
        const bool cancel = std::any_of(pointer.begin(), pointer.end(), [](const gt3r::PointerInput::Action& a) {
            return a.kind == gt3r::PointerInput::Action::Kind::Click || a.kind == gt3r::PointerInput::Action::Kind::Back;
        });
        if (releasing_) {
            const auto at_rest = [](const gt3r::PadState& s) {
                bool rest = s.buttons == 0;
                for (u8 v : s.axes) rest &= std::abs(int(v) - 128) < 40;
                return rest;
            };
            if (cancel || app.menu().pressed(PadButton::Triangle)) return end_capture(app);
            if ((at_rest(in.any_device_pad()) && at_rest(in.pad(player_))) || capture_left_ <= 0) {
                releasing_ = false, capture_left_ = 6.0;
                if (chord_ >= 0) in.begin_chord_capture(player_);
                else in.begin_capture(player_);
            }
            return;
        }
        if (cancel || (capture_left_ <= 0 && in.chord_so_far().empty())) in.cancel_capture();
        if (chord_ >= 0) {
            if (const auto got = in.poll_chord()) {
                if (!got->inputs.empty() && !fits(got->inputs.front())) other_kind();
                else in.bind_action(player_, gt3r::PadAction(chord_), *got, replace_), changed_ = true;
            } else if (in.capturing()) return;
        } else if (const auto got = in.poll_capture(); got && !fits(got->source)) {
            other_kind();
        } else if (got) {
            const bool bound = target_.menu ? in.bind(player_, target_.target, got->source, replace_, got->rest)
                                            : in.bind_race(player_, target_.target, got->source, replace_, got->rest);
            if (bound) changed_ = true;
            else { // a button or key on a whole axis
                const gt3r::PadAxis axis = target_.target.axis;
                note_ = axis == gt3r::PadAxis::RX   ? "A button or key can't look both ways: bind it to Look left or Look right."
                        : axis == gt3r::PadAxis::RY ? "A button or key can't look both ways: bind it to Look back."
                                                    : "A button or key can't steer both ways: bind it to Steer left or Steer right.";
                note_left_ = 4;
            }
        } else if (in.capturing()) return;
        end_capture(app);
    }

    // Whether an input is of this page's kind of device: a key or the mouse on Keyboard, anything else on the others.
    bool fits(const gt3r::InputSource& s) const {
        using K = gt3r::InputSource::Kind;
        return (s.kind == K::Key || s.kind == K::Mouse || s.kind == K::MouseAxis) == (page_ == kKeyboard);
    }
    void other_kind() {
        note_ = page_ == kKeyboard ? "That is a controller's: bind it on the Controller page." : "That is a key or the mouse: bind it on the Keyboard page.";
        note_left_ = 4;
    }

    void end_capture(App& app) {
        app.input().cancel_capture();
        capturing_ = releasing_ = false, chord_ = -1;
        app.menu().suppress(); // the captured (or cancelling) press is not also a menu press
    }

    void begin(gt3r::InputManager& in, const Binding& b, bool replace) {
        guard_edit(in, b, [this, b, replace] { target_ = b, replace_ = replace, capturing_ = releasing_ = true, chord_ = b.action, capture_left_ = 1.5; });
    }

    // The highlighted row's binding, if it is one.
    const Binding* selected_binding() const {
        return rows_.selected >= 0 && rows_.selected < int(bound_.size()) && bound_[size_t(rows_.selected)] ? &*bound_[size_t(rows_.selected)] : nullptr;
    }
    // (Each row with a binding has its own clear.)
    void clear_selected() { rows_.rows[size_t(rows_.selected)].clear(); }

    // An edit while a layout is chosen makes new custom bindings from it plus the edit. When custom ones are kept, that
    // replaces them: asked first, Cancel selected.
    void guard_edit(gt3r::InputManager& in, const Binding& b, std::function<void()> edit) {
        const bool race = !b.menu;
        if (b.action >= 0 || (race ? in.is_race_custom(player_) : in.is_custom(player_)) || !in.has_custom(player_, race)) return edit();
        static const char* const kKinds[] = {"the controller layout", "the wheel layout", "the keyboard layout", "no buttons"};
        const std::string text = race ? std::string("Replace your custom race controls with ") + (in.race_layout(player_) == "gt3" ? "Gran Turismo 4 original" : "Modern") + " plus this change?"
                                      : std::string("Replace your custom menu buttons with ") + kKinds[size_t(in.kind(player_))] + " plus this change?";
        if (NativePage::on()) {
            question_.ask(race ? "Race controls" : "Menu buttons", {text}, "Replace", "Cancel", [this, edit] { edit(), changed_ = true; });
            return;
        }
        confirm_.ask("Replace bindings?", {text}, "Replace", "Cancel", [this, edit] { edit(), changed_ = true; });
    }

    void clear(gt3r::InputManager& in, const Binding& b) {
        const gt3r::BindingSet s = page_ == kKeyboard ? gt3r::BindingSet::Keyboard : gt3r::BindingSet::Controller; // (the other's stay)
        if (b.action >= 0) in.clear_action(player_, gt3r::PadAction(b.action), s);
        else if (b.menu) in.clear_target(player_, b.target, s);
        else in.clear_race_target(player_, b.target, s);
    }

    void build(App& app) {
        gt3r::InputManager& in = app.input();
        rows_.rows.clear();
        bound_.clear();
        if (list_ != List::None) list_rows(in);
        else if (page_ == kTouch) touch_rows(app, rows_);
        else if (page_ == kKeyboard) keyboard_rows(in);
        else if (page_ == kWheel) wheel_rows(in);
        else pad_rows(app, in);
        for (PageRow& r : rows_.rows)
            if (r.help.empty() && r.kind != PageRow::Kind::Info) r.help = settings_help(r.label);
        bound_.resize(rows_.rows.size());
    }

    void pad_rows(App& app, gt3r::InputManager& in) {
        const int p = player_;
        std::vector<std::pair<std::string, std::string>> devices{{"auto", "Automatic"}};
        for (const std::string& n : in.device_names())
            if (std::none_of(devices.begin(), devices.end(), [&](const auto& d) { return d.first == n; })) devices.emplace_back(n, n);
        if (in.device_filter(p) != "auto" && !in.keyboard_only(p) && std::none_of(devices.begin(), devices.end(), [&](const auto& d) { return d.first == in.device_filter(p); }))
            devices.emplace_back(in.device_filter(p), in.device_filter(p) + " (not connected)");
        devices.emplace_back(gt3r::InputManager::kKeyboardOnly, "Keyboard only");
        rows_.pick("Controller", devices, in.device_filter(p), [&in, p](const std::string& v) { in.set_device_filter(p, v); });
        // The hints' button icons, for every player: as the controller reports itself, or always
        // PlayStation's / Xbox's (a pad SDL takes for another make shows the wrong ones).
        rows_.pick("Button icons", {{"auto", "Automatic (as the controller reports)"}, {"playstation", "PlayStation"}, {"xbox", "Xbox 360"}},
                   app.config().get("controls", "button_icons").value_or("auto"),
                   [&app](const std::string& v) { app.config().set("controls", "button_icons", v); });
        const bool wheel = in.wheel_steering(p);
        if (wheel) rows_.info("A wheel drives now: its buttons are on the Wheel page", "");
        else binding_rows(in);
        if (!wheel) feel_rows(in);
        rows_.heading("Vibration");
        {
            // Off is the game's own vibration option (the DualShock 2's "ON", per player), which the race honors whatever the kind.
            GameOptions* o = options_->state() ? options_.get() : nullptr;
            std::vector<std::pair<std::string, std::string>> kinds{{"auto", "Automatic (Modern)"}, {"modern", "Modern"}, {"gt3", "Gran Turismo 4 original"}};
            if (o) kinds.insert(kinds.begin(), {"off", "Off"});
            rows_.pick("Rumble", kinds, o && !o->vibration(p) ? "off" : in.rumble_mode(p), [&in, p, o](const std::string& v) {
                if (o) o->set_vibration(p, v != "off");
                if (v != "off") in.set_rumble_mode(p, v);
            });
            rows_.slider("Rumble strength", in.rumble_strength(p), 0, gt3r::InputManager::kRumbleStrengthMax, 0.05f, percent,
                         [&in, p](float v) { in.set_rumble_strength(p, v); });
        }
        if (!wheel) {
            rows_.action("Try the motors", "half a second", "try", [this] { test_left_ = 0.5; });
            rows_.heading("Triggers and tilting");
            gt3r::ForceFeedbackConfig ffb = in.ffb_config();
            const auto set_ffb = [&in, ffb](auto&& change) {
                gt3r::ForceFeedbackConfig c = ffb;
                change(c);
                in.set_ffb_config(c);
            };
            rows_.pick("Triggers", {{"off", "Free"}, {"on", "Brake resistance, the edge of grip"}}, ffb.triggers ? "on" : "off",
                       [set_ffb](const std::string& v) { set_ffb([&](auto& c) { c.triggers = v == "on"; }); });
            if (ffb.triggers) {
                rows_.slider("Brake trigger's resistance", ffb.trigger_force, 0, 1, 0.05f, percent, [set_ffb](float v) { set_ffb([&](auto& c) { c.trigger_force = v; }); });
                rows_.slider("Throttle trigger's buzz", ffb.throttle_buzz, 0, 1, 0.05f, percent, [set_ffb](float v) { set_ffb([&](auto& c) { c.throttle_buzz = v; }); });
            }
            const Binding steer = axis("", gt3r::InputSource::Half::Full);
            const bool tilts = tilt_bound(in, steer.target);
            if (in.kind(p) == gt3r::DeviceKind::Pad)
                rows_.pick("Tilting the controller", {{"off", "Does nothing"}, {"on", "Steers"}}, tilts ? "on" : "off", [&in, p, steer](const std::string& v) {
                    gt3r::InputSource tilt;
                    tilt.kind = gt3r::InputSource::Kind::Tilt;
                    if (v == "on") in.bind_race(p, steer.target, tilt, false);
                    else in.clear_race_target(p, steer.target, gt3r::BindingSet::Keyboard);
                });
        }
        rows_.heading("Every controller");
        reading_rows(app, rows_);
        if (rows_.rows.back().kind == PageRow::Kind::Heading) rows_.rows.pop_back(); // (a phone has none)
    }

    void keyboard_rows(gt3r::InputManager& in) {
        const int p = player_;
        rows_.pick("Keyboard", {{"off", "Does nothing while a controller is there"}, {"on", "Also drives"}}, in.keyboard_enabled(p) ? "on" : "off", [&in, p](const std::string& v) { in.set_keyboard(p, v == "on"); });
        binding_rows(in);
        active_steering_row(p);
#if !GT3R_XR
        // Mouse steering (ours, the engine's as GT3 Revisited has it; computers): the arrow's place across the window steers like
        // a wheel, its middle straight ahead; with the pedals, the left button accelerates and the right one brakes. It adds to
        // the race controls in use.
        if (!gt3r::platform::is_mobile()) {
            using MS = gt3r::InputManager::MouseSteering;
            const MS ms = in.mouse_steering(p);
            rows_.pick("Mouse steering", {{"off", "Off"}, {"steer", "Steer"}, {"pedals", "Steer, left button gas, right button brake"}},
                       ms == MS::Pedals ? "pedals" : ms == MS::Steer ? "steer" : "off",
                       [&in, p](const std::string& v) { in.set_mouse_steering(p, v == "pedals" ? MS::Pedals : v == "steer" ? MS::Steer : MS::Off); });
            if (ms != MS::Off)
                rows_.slider("Mouse steering width, lock to lock", in.mouse_steering_width(p), gt3r::InputManager::kMouseWidthMin, gt3r::InputManager::kMouseWidthMax, 0.05f,
                             [](float v) { return percent(v) + " of the window"; }, [&in, p](float v) { in.set_mouse_steering_width(p, v); });
        }
#endif
    }

    void wheel_rows(gt3r::InputManager& in) {
        const int p = player_;
        if (in.wheel_steering(p)) {
            binding_rows(in);
            gt3r::ForceFeedbackConfig ffb = in.ffb_config();
            const auto set_ffb = [&in, ffb](auto&& change) {
                gt3r::ForceFeedbackConfig c = ffb;
                change(c);
                in.set_ffb_config(c);
            };
            rows_.pick("Wheel driven as", {{"3", "Driving Force Pro (900 degrees)"}, {"2", "Driving Force (200 degrees)"}}, std::to_string(int(wheel_.wheel)),
                       [this](const std::string& v) { wheel_.wheel = u8(std::atoi(v.c_str())); });
            rows_.slider("Wheel's rotation, as its driver has it", wheel_.rotation, 180, 1440, 30, [](float v) { return std::to_string(int(v)) + " degrees"; }, [this](float v) { wheel_.rotation = v; });
            // One setting with the game's own ("WHEEL FEEDBACK", per player): the force is sent when both are on.
            GameOptions* o = options_->state() ? options_.get() : nullptr;
            const bool forces = ffb.wheel && (!o || o->wheel_feedback(p));
            rows_.pick("Force feedback", {{"off", "None"}, {"on", "From the road"}}, forces ? "on" : "off", [set_ffb, o, p](const std::string& v) {
                const bool on = v == "on";
                if (o) o->set_wheel_feedback(p, on);
                if (on || !o) set_ffb([&](auto& c) { c.wheel = on; }); // (ours stays on while the game's is per player)
            });
            rows_.pick("Force model", {{"auto", "Automatic (Modern)"}, {"modern", "Modern"}, {"gt3", "Gran Turismo 4 original"}}, ffb.wheel_mode,
                       [set_ffb](const std::string& v) { set_ffb([&](auto& c) { c.wheel_mode = v; }); });
            rows_.slider("Strength", ffb.strength, 0, 2, 0.05f, percent, [set_ffb](float v) { set_ffb([&](auto& c) { c.strength = v; }); });
            rows_.slider("Steering force", ffb.steering, 0, 1, 0.05f, percent, [set_ffb](float v) { set_ffb([&](auto& c) { c.steering = v; }); });
            rows_.slider("Centering spring", ffb.spring, 0, 1, 0.05f, percent, [set_ffb](float v) { set_ffb([&](auto& c) { c.spring = v; }); });
            if (!ffb.gt3_wheel()) rows_.slider("Lighter in understeer by", ffb.understeer, 0, 1, 0.05f, percent, [set_ffb](float v) { set_ffb([&](auto& c) { c.understeer = v; }); });
            rows_.pick("Force's direction", {{"off", "As the wheel gives it"}, {"on", "The other way"}}, ffb.invert ? "on" : "off",
                       [set_ffb](const std::string& v) { set_ffb([&](auto& c) { c.invert = v == "on"; }); });
        } else {
            rows_.info("No wheel drives now: more is here once one is connected", "");
        }
        rows_.action("Clutch and shifter", "", "open", [this] { open(List::Clutch); });
        if (in.wheel_steering(p)) feel_rows(in);
        steering_rows(p);
    }

    // The race's layout and the ways to the bindings.
    void binding_rows(gt3r::InputManager& in) {
        const int p = player_;
        if (!in.wheel_steering(p)) {
            const size_t at = rows_.rows.size();
            std::vector<std::pair<std::string, std::string>> layouts{{"modern", "Modern"}, {"gt3", "Gran Turismo 4 original"}};
            const bool custom = in.is_race_custom(p);
            if (custom || in.has_custom(p, true)) layouts.emplace_back("custom", "Custom");
            rows_.pick("Race controls", layouts, custom ? "custom" : in.race_layout(p), [&in, p](const std::string& v) {
                if (v == "custom") in.use_custom(p, true);
                else in.set_race_layout(p, v);
            });
            if (in.race_uses_menu_pad(p))
                rows_.rows[at].help = "Gran Turismo 4 original: the race reads the menu buttons, shown here as each race control. Changing one makes custom race controls from it plus the change.";
        }
        const bool keys = page_ == kKeyboard;
        rows_.action(keys ? "Race keys" : "Race buttons", in.is_race_custom(p) ? "your own" : "", "open", [this] { open(List::Race); });
        rows_.action(keys ? "Menu keys" : "Menu buttons", in.is_custom(p) ? "your own" : "", "open", [this] { open(List::Menu); });
    }

    // What is bound: this page's kind of device's inputs.
    void list_rows(gt3r::InputManager& in) {
        const int p = player_;
        const auto add = [&](const Binding& b) {
            bound_.resize(rows_.rows.size());
            PageRow& r = rows_.action(b.label, bound(in, b), "bind", [this, &in, b] { begin(in, b, true); });
            r.other = [this, &in, b] { begin(in, b, false); }, r.other_hint = "Add binding";
            r.clear = [this, &in, b] { guard_edit(in, b, [this, &in, b] { clear(in, b), changed_ = true; }); };
            if (capturing_ && target_.label == b.label && target_.menu == b.menu && target_.action == b.action) r.value = releasing_ ? "let go first" : "press it now";
            bound_.push_back(b);
        };
        if (list_ == List::Clutch) {
            Binding clutch;
            clutch.label = "Clutch";
            clutch.target = gt3r::clutch_target();
            add(clutch);
            if (bound(in, clutch) != "-") {
                const float grip = in.clutch_grip(p), engaged = in.clutch_engaged(p);
                rows_.slider("Clutch starts to grip at", grip, gt3r::InputManager::kClutchGapMin, 1, 0.01f,
                             [](float v) { return percent(v) + " pressed"; },
                             [&in, p](float v) { in.set_clutch_grip(p, v); });
                rows_.slider("Clutch fully engaged at", engaged, 0, 1 - gt3r::InputManager::kClutchGapMin, 0.01f,
                             [](float v) { return percent(v) + " pressed"; },
                             [&in, p](float v) { in.set_clutch_engaged(p, v); });
            }
            for (int gear = 0; gear < gt3r::kGearSlotCount; ++gear) {
                Binding gate;
                gate.label = gear == 0 ? "Gear R" : "Gear " + std::to_string(gear);
                gate.target = gt3r::gear_slot(gear);
                add(gate);
            }
            return;
        }
        if (list_ == List::Menu) {
            for (const auto& [name, button] : {std::pair<const char*, PadButton>{"Cross (confirm)", PadButton::Cross}, {"Triangle (back)", PadButton::Triangle}, {"Circle", PadButton::Circle},
                                               {"Square", PadButton::Square}, {"Up", PadButton::Up}, {"Down", PadButton::Down}, {"Left", PadButton::Left}, {"Right", PadButton::Right},
                                               {"L1", PadButton::L1}, {"R1", PadButton::R1}, {"L2", PadButton::L2}, {"R2", PadButton::R2}, {"Start", PadButton::Start}, {"Select", PadButton::Select}})
                add(this->button(name, button, true));
            rows_.action("Every menu button and key", in.is_custom(p) ? "as bound here" : "as it comes", "as it comes", [&in, p] { in.reset_bindings(p); });
            return;
        }
        for (const Binding& b : bindings(in)) add(b);
        rows_.heading("Songs (any buttons or keys, held together)");
        for (const gt3r::PadAction a : {gt3r::PadAction::NextSong, gt3r::PadAction::PreviousSong}) {
            Binding b;
            b.label = a == gt3r::PadAction::NextSong ? "Next song" : "Song before", b.action = int(a);
            add(b);
        }
        rows_.heading("");
        rows_.action("Every race button and key", in.is_race_custom(p) ? "as bound here" : "as it comes", "as it comes", [&in, p] { in.set_race_layout(p, in.race_layout(p)); });
    }

    // How steering is read, and the game's own help with it.
    void feel_rows(gt3r::InputManager& in) {
        const int p = player_;
        rows_.heading("Steering");
        rows_.slider("Steering dead zone", in.steering_deadzone(p), 0, gt3r::InputManager::kSteeringDeadzoneMax, 0.01f, percent, [&in, p](float v) { in.set_steering_deadzone(p, v); });
        rows_.slider("Steering response", in.steering_curve(p), gt3r::InputManager::kSteeringCurveMin, gt3r::InputManager::kSteeringCurveMax, 0.05f,
                     [](float v) {
                         char b[48];
                         std::snprintf(b, sizeof b, v > 1.001f ? "%.2f, finer near the center" : v < 0.999f ? "%.2f, quicker off the center" : "%.2f, as you steer", double(v));
                         return std::string(b);
                     },
                     [&in, p](float v) { in.set_steering_curve(p, v); });
        if (!in.wheel_steering(p)) {
            // Ours: the stick turns the console's GT FORCE wheel (input::StickWheel).
            input::StickWheelSettings& s = wheel_.stick[size_t(p)];
            using S = input::StickWheelSettings;
            rows_.pick("Left stick steers as", {{"off", "A stick"}, {"on", "A GT FORCE wheel"}}, s.on ? "on" : "off", [&s](const std::string& v) { s.on = v == "on"; }).help =
                "A GT FORCE wheel: the stick turns a steering wheel, and the car steers as it does with one. The steering type below (Amateur to Simulation) applies to it.";
            if (s.on) {
                rows_.slider("Stick wheel sensitivity", s.sensitivity, S::kSensitivityMin, S::kSensitivityMax, 0.05f, percent, [&s](float v) { s.sensitivity = v; }).help =
                    "How far the wheel turns for the stick. 100%: full lock with the stick all the way over. 200%: with the stick half way. 50%: only half of the lock.";
                rows_.slider("Stick wheel turn speed", s.speed, S::kSpeedMin, S::kSpeedMax, 20, [](float v) { return std::to_string(int(std::lround(v))) + " degrees a second"; },
                             [&s](float v) { s.speed = v; }).help = "How fast the wheel follows the stick, and comes back to the center. It is 100 degrees from the center to full lock.";
            }
        }
        active_steering_row(p);
    }
    void active_steering_row(int p) {
        if (GameOptions* o = options_->state() ? options_.get() : nullptr)
            rows_.pick("Active steering", {{"off", "Not used"}, {"on", "Helps against spins"}}, o->active_steering(p) ? "on" : "off",
                       [o, p](const std::string& v) { o->set_active_steering(p, v == "on"); });
    }

    // The game's options for its wheels (its Options' Steering page), this player's.
    void steering_rows(int p) {
        rows_.heading("Wheels (the game's own options)");
        GameOptions* o = options_->state() ? options_.get() : nullptr;
        if (!o) {
            rows_.info(options_->why(), "");
            return;
        }
        rows_.pick("Steering type (GT FORCE, Driving Force)", {{"AMATEUR", "Amateur"}, {"PROFESSIONAL", "Professional"}, {"SIMULATION", "Simulation"}},
                   o->steering_type(p), [o, p](const std::string& v) { o->set_steering_type(p, v); });
        rows_.pick("Power assist (Driving Force Pro)", {{"off", "None"}, {"on", "Assisted"}}, o->power_assist(p) ? "on" : "off",
                   [o, p](const std::string& v) { o->set_power_assist(p, v == "on"); });
        rows_.pick("Force strength (Driving Force Pro)", {{"0", "Weak"}, {"1", "Strong"}}, o->force_strength(p) > 0 ? "1" : "0",
                   [o, p](const std::string& v) { o->set_force_strength(p, v == "1" ? 1 : 0); });
    }

    static Binding button(const char* label, PadButton b, bool menu = false) {
        Binding x;
        x.label = label, x.menu = menu;
        x.target.kind = PadTarget::Kind::Button, x.target.button = b;
        return x;
    }
    static Binding axis(const char* label, gt3r::InputSource::Half half) {
        Binding x;
        x.label = label;
        x.target.kind = PadTarget::Kind::Axis, x.target.axis = gt3r::PadAxis::LX, x.target.half = half;
        return x;
    }
    // A race pad axis, by the engine's name for it.
    static Binding axis(gt3r::InputSource::Half half, gt3r::PadAxis on) {
        Binding x;
        x.target.kind = PadTarget::Kind::Axis, x.target.axis = on, x.target.half = half;
        x.label = std::string(gt3r::race_action_name(x.target));
        return x;
    }

    std::vector<Binding> bindings(const gt3r::InputManager& in) const {
        const bool wheel = in.wheel_steering(player_);
        std::vector<Binding> out{axis("Steer (an axis)", gt3r::InputSource::Half::Full), axis("Steer left", gt3r::InputSource::Half::Negative), axis("Steer right", gt3r::InputSource::Half::Positive),
                                 button("Accelerate", PadButton::Cross), button("Brake", PadButton::Square), button("Handbrake", PadButton::Circle), button("Reverse", PadButton::Triangle)};
        // The nitrous (player_controls.h kNitrousControl): the engine's extra control, on every device.
        Binding nitrous;
        nitrous.label = "Nitrous", nitrous.target = gt3r::extra_control(input::kNitrousControl);
        if (wheel) {
            for (const Binding& b : {button("Right paddle", PadButton::R1), button("Left paddle", PadButton::L1), button("Lever: shift up", PadButton::R2), button("Lever: shift down", PadButton::L2),
                                     button("Change view", PadButton::Select, true), button("Look back (wheel's Down)", PadButton::Down), button("Ghost (wheel's Up)", PadButton::Up),
                                     button("Pause", PadButton::Start)})
                out.push_back(b);
            out.push_back(nitrous);
        } else {
            // The look round the car after Look back, as the shared engine's settings have it (gt3r::race_action_name): the
            // right stick on the whole axes, buttons and keys on Look left / right (RX's halves; behind is Look back's).
            // Look left / right lists its stick only, its halves having rows of their own; Look ahead / behind its halves too.
            using H = gt3r::InputSource::Half;
            Binding ahead = axis(H::Full, gt3r::PadAxis::RY);
            ahead.halves = true;
            for (const Binding& b : {button("Shift up", PadButton::R2), button("Shift down", PadButton::L2), button("Change view", PadButton::R1), button("Look back", PadButton::L1),
                                     axis(H::Full, gt3r::PadAxis::RX), ahead, axis(H::Negative, gt3r::PadAxis::RX), axis(H::Positive, gt3r::PadAxis::RX),
                                     nitrous, button("Driving line (license tests)", PadButton::Down), button("Ghost", PadButton::Up), button("Pause", PadButton::Start)})
                out.push_back(b);
        }
        return out;
    }

    bool tilt_bound(const gt3r::InputManager& in, const PadTarget& target) const {
        for (const gt3r::Binding& x : in.race_profile(player_).bindings)
            if (x.target == target && x.source.kind == gt3r::InputSource::Kind::Tilt) return true;
        return false;
    }

    std::string bound(const gt3r::InputManager& in, const Binding& b) const {
        std::string out;
        if (b.action >= 0) {
            for (const gt3r::Chord& c : in.actions(player_).of(gt3r::PadAction(b.action)))
                if (!c.inputs.empty() && fits(c.inputs.front())) out += (out.empty() ? "" : ", ") + in.describe(player_, c);
            return out.empty() ? "-" : out;
        }
        const gt3r::Profile& p = b.menu ? in.profile(player_) : in.race_profile(player_);
        // (under "original" the menu bindings, each on the race control it does: input::original_race_copy)
        const bool original = !b.menu && in.race_uses_menu_pad(player_) && !in.wheel_steering(player_);
        for (const gt3r::Binding& x : p.bindings)
            for (const gt3r::Binding& r : original ? input::original_race_copy(x) : std::vector<gt3r::Binding>{x})
                if (!fits(r.source)) continue;
                else if (r.target == b.target) out += (out.empty() ? "" : ", ") + in.describe(player_, r.source);
                else if (b.halves && r.target.kind == PadTarget::Kind::Axis && r.target.axis == b.target.axis)
                    out += (out.empty() ? "" : ", ") + std::string(r.target.half == gt3r::InputSource::Half::Positive ? "+" : "-") + in.describe(player_, r.source);
        return out.empty() ? "-" : out;
    }

    void save(App& app) {
        input::save_config(app.input(), app.config());
        wheel_.save(app.config());
        app.save_config();
        changed_ = false;
    }

    int player_ = 0;
    std::vector<Page> pages_{kPad, kKeyboard, kWheel}; // the tabs
    Page page_ = kPad;
    List list_ = List::None;
    int list_from_ = 0;                     // the row the bindings were opened from
    bool to_game_ = false;                  // opened from the game's pages (the Options' controller pages): back goes to them
    bool alone_ = false;                    // one page only, without tabs (a tile of the game's Options)
    std::string first_row_;                 // the row of the section the page was opened at, selected once the rows are there
    std::shared_ptr<GameOptions> options_;  // the game's own options shown here
    gt3r::MenuScroll meters_;
    PageQuestion confirm_;                 // Replace your custom bindings? (guard_edit)
    std::string message_;                   // a write of the saved game that failed
    std::string note_;                      // why the last input was not bound, for note_left_ seconds
    double note_left_ = 0;
    input::WheelSettings wheel_;
    input::StickWheel stick_wheel_;         // the left stick as a wheel, turning as it would in a race
    input::RaceInput now_;                  // what the race would be given now
    PageRows rows_;
    NativePage native_;
    PageQuestion question_;
    std::vector<std::optional<Binding>> bound_; // per row: what it binds
    Binding target_;                            // being captured
    double capture_left_ = 0;                   // seconds before the capture gives up
    int chord_ = -1;
    bool replace_ = true, capturing_ = false, releasing_ = false, changed_ = false;
    double test_left_ = 0;
};

} // namespace

std::unique_ptr<Screen> make_controls_screen(App& app, int player, bool to_game, ControlsSection section, std::shared_ptr<GameOptions> options, bool alone) {
    return std::make_unique<ControlsScreen>(app, std::clamp(player, 0, gt3r::InputManager::kMaxPlayers - 1), to_game, section, std::move(options), alone);
}

} // namespace gt4r
