// The Options' HUD Layout: the race display itself, with values of a race, over a stand-in for one: its parts dragged where the
// player wants them, sized (pinch, the mouse wheel or - / +) and hidden, for the chase views and for the driver's. Each finished
// change is kept in config.ini at once ([hud], race/hud_spots.h). On touch screens the driving controls are drawn as in a race,
// so that the parts can be put clear of them.

#include "gt4r/app/app.h"
#include "gt4r/app/race_hud.h"
#include "gt4r/formats/course/course_file.h"
#include "gt4r/race/hud_spots.h"

#include "app/ui.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gt4r {

using gt3r::PointerEvent;
using gt3r::UiRect;
using race::HudPiece;
using race::HudSpot;
using race::HudView;

namespace {

constexpr float kSizeStep = 0.1f;  // - / +
constexpr float kDragStart = 5;    // units a press moves before it drags (a tap selects)
constexpr float kSnap = 4;         // a part's middle this close to the picture's middle snaps onto it
constexpr Color kPick{236, 184, 36}; // (the menus' pointer's yellow)

float snap_size(float s) { return std::clamp(std::round(s * 20) / 20, race::kHudSizeMin, race::kHudSizeMax); }

class HudEditorScreen : public Screen {
public:
    bool follows_aspect() const override { return true; } // (laid out as a race's picture is)
    gt3r::TouchLayout touch_layout() const override { return gt3r::TouchLayout::Driving; } // (shown, not pressed)
    bool takes_touch(float, float) const override { return true; }

    void update(App& app, double dt) override {
        init(app);
        time_ += dt;
        if (app.scripted()) follow_script(app);
        const MenuInput& m = app.menu();
        if (m.pressed(PadButton::Triangle) || m.pressed(PadButton::Start)) return leave(app);
        if (m.pressed(PadButton::Select)) switch_view();
        if (m.pressed(PadButton::L1)) step(-1);
        if (m.pressed(PadButton::R1)) step(1);
        if (!sel_) return;
        if (m.pressed(PadButton::Square)) hide();
        if (m.pressed(PadButton::Circle)) reset_one();
        if (m.pressed(PadButton::L2)) size(spot().size - kSizeStep);
        if (m.pressed(PadButton::R2)) size(spot().size + kSizeStep);
        if (const int x = m.horizontal(), y = m.vertical(); (x || y) && boxes_[at()].w > 0) {
            const SDL_FPoint c = middle(boxes_[at()]);
            aim({c.x + float(x) * 3, c.y + float(y) * 3});
        }
    }

    void on_event(App& app, const SDL_Event& e) override {
        init(app);
        // Fingers lifted while the app is in the background never report "up".
        if (e.type == SDL_EVENT_WILL_ENTER_BACKGROUND || e.type == SDL_EVENT_DID_ENTER_BACKGROUND || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            pointers_.clear();
            mode_ = Mode::None, snapped_ = false;
            return;
        }
        if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            const float steps = e.wheel.y * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f);
            if (const auto p = piece_at(e.wheel.mouse_x, e.wheel.mouse_y, 0)) sel_ = p;
            if (sel_ && steps != 0) size(spot().size + (steps > 0 ? 0.05f : -0.05f));
            return;
        }
        const PointerEvent pe = gt3r::pointer_event(e);
        switch (pe.kind) {
        case PointerEvent::Kind::Down: down(pe); break;
        case PointerEvent::Kind::Move: move(pe); break;
        case PointerEvent::Kind::Up: up(app, pe); break;
        case PointerEvent::Kind::None: break;
        }
    }

    void render(App& app, Ui& ui) override {
        init(app);
        w_ = ui.width();
        draw_race(app, ui);
        settle(app, ui);
        if (dirty_ && mode_ == Mode::None) dirty_ = false, app.set_hud_spots(gt7_, spots_);
        if (!hud_ || !hud_->ready()) {
            ui.text_center_in(0, w_, 176, "This disc's race display cannot be laid out.", colors::kText);
            return;
        }
        if (snapped_) ui.fill(w_ / 2 - 0.5f, 0, 1, float(Ui::kHeight), Color{kPick.r, kPick.g, kPick.b, 130});
        draw_marks(ui);
        place_panel(app, ui);
        if (mode_ != Mode::Move && mode_ != Mode::Pinch) draw_panel(ui);
    }

private:
    enum class Mode : u8 { None, Press, Move, Pinch, Tool, Panel, Ignore };
    enum class Tool : u8 { Chase, Driver, ResetAll, Done, Smaller, Bigger, Hide, ResetOne };
    struct Button {
        UiRect r;
        Tool id;
        std::string label;
        bool on = false;
    };
    struct Pointer {
        u64 id = 0;
        float x = 0, y = 0;
    };

    void init(App& app) {
        if (ready_) return;
        ready_ = true;
        gt7_ = app.video().race_display == settings::RaceDisplay::Gt7;
        mod_ = app.chosen_mod_hud() != nullptr;
        spots_ = app.hud_spots(gt7_);
        // (any course's map stands for the race's)
        for (const char* course : {"tsukuba", "midfield", "highspeedring", "grandvalley"}) {
            course_ = app.vfs()->read(std::string("crs/") + course);
            if (course_) break;
        }
        ByteSpan map;
        try {
            if (course_) map = course::CourseFile::parse(*course_).section(*course_, course::kSlotMiniMap);
        } catch (const std::exception&) {
            map = {};
        }
        hud_ = std::make_unique<RaceHud>(app, map);
        sample();
    }

    // A race in full swing: every part has something to show.
    void sample() {
        HudState& s = state_;
        s.gt7 = gt7_;
        s.speed = 47.5f, s.rpm = 6300, s.red_line = 7500, s.rev_dial = 9000, s.gear = 4, s.top_speed = 80;
        s.signs = {2, 2, 2};
        s.place = 2, s.field_size = 6, s.lap = 2, s.laps = 5;
        s.lap_ms = 48'326, s.best_ms = 92'518, s.last_ms = 93'204, s.total_ms = 141'530;
        for (int i = 0; i < 6; ++i) s.standings.push_back({i + 1, i == 1 ? "You" : "Driver " + std::to_string(i < 1 ? 1 : i), i * 1'240, i == 1});
        s.lateral_g = 0.45f, s.throttle = 0.8f, s.brake = 0.25f;
        s.suggested_gear = 3;
        s.trip_m = 3'480, s.odometer_m = 12'345'600;
        s.fuel = 0.7f, s.nitrous = 0.6f;
        s.turbo = true, s.boost = 1.6f;
        s.tires_on = true;
        for (u32& c : s.tire_rgb) c = 0x40C850;
    }

    // --- the parts -------------------------------------------------------------------------------------------------------------
    size_t at() const { return size_t(*sel_); }
    HudSpot& spot() { return spots_[*sel_]; }
    static SDL_FPoint middle(const SDL_FRect& r) { return {r.x + r.w / 2, r.y + r.h / 2}; }
    bool here(HudPiece p) const {
        const HudView v = race::hud_view(p);
        return race::hud_has(p, gt7_) && (v == HudView::Both || (v == HudView::Driver) == state_.driver_view);
    }
    void step(int by) {
        int i = sel_ ? int(*sel_) : by > 0 ? -1 : int(race::kHudPieces);
        for (size_t n = 0; n < race::kHudPieces; ++n) {
            i = (i + by + int(race::kHudPieces)) % int(race::kHudPieces);
            if (here(HudPiece(i))) break;
        }
        sel_ = HudPiece(i);
    }
    void switch_view() {
        state_.driver_view = !state_.driver_view;
        if (sel_ && !here(*sel_)) sel_.reset();
        aim_.reset(), panel_placed_ = false;
    }
    void hide() { spot().hidden = !spot().hidden, dirty_ = true; }
    void reset_one() { spot() = {}, aim_.reset(), dirty_ = true; }

    // The selected part with its middle at `to`. One still in its first place is where the touch controls pushed it, perhaps drawn
    // smaller: it keeps that size as it is taken from there (settle).
    void aim(SDL_FPoint to) {
        if (!sel_ || boxes_[at()].w <= 0) return;
        if (!spot().moved()) match_ = boxes_[at()].w, spot().x = 0.1f;
        aim_ = to, dirty_ = true;
    }
    // Another size about its middle.
    void size(float s) {
        if (!sel_ || boxes_[at()].w <= 0 || snap_size(s) == spot().size) return;
        if (!aim_) aim(middle(boxes_[at()]));
        match_ = 0;
        spot().size = snap_size(s);
    }
    // The part drawn where it is wanted, whole in the picture: its place found from what it took of it.
    void settle(App& app, Ui& ui) {
        if (!aim_ || !sel_) return aim_.reset();
        const float k = RaceHud::canvas().h / 480.0f;
        for (int i = 0; i < 4; ++i) {
            const SDL_FRect b = boxes_[at()];
            if (b.w <= 0) break;
            if (match_ > 0) {
                const float s = snap_size(spot().size * match_ / b.w);
                match_ = 0;
                if (s != spot().size) {
                    spot().size = s;
                    draw_race(app, ui);
                    continue;
                }
            }
            const auto within = [](float c, float size, float room) { return size < room ? std::clamp(c, size / 2, room - size / 2) : room / 2; };
            const SDL_FPoint c = middle(b);
            const float dx = (within(aim_->x, b.w, w_) - c.x) / k, dy = (within(aim_->y, b.h, float(Ui::kHeight)) - c.y) / k;
            if (std::fabs(dx) < 0.15f && std::fabs(dy) < 0.15f) break;
            spot().x = std::round((spot().x + dx) * 10) / 10, spot().y = std::round((spot().y + dy) * 10) / 10;
            draw_race(app, ui);
        }
        aim_.reset();
    }

    std::optional<HudPiece> piece_at(float x, float y, float reach) const {
        std::optional<HudPiece> best;
        float least = 1e9f;
        for (size_t i = 0; i < race::kHudPieces; ++i) {
            const SDL_FRect& b = boxes_[i];
            if (b.w <= 0 || x < b.x - reach || y < b.y - reach || x > b.x + b.w + reach || y > b.y + b.h + reach) continue;
            if (const float area = b.w * b.h; area < least) least = area, best = HudPiece(i); // (the smallest: one over another can be taken)
        }
        return best;
    }

    // --- fingers and the mouse ---------------------------------------------------------------------------------------------------
    const Button* button_at(float x, float y) const {
        for (const Button& b : buttons_)
            if (b.r.contains(x, y)) return &b;
        return nullptr;
    }
    float spread() const { return std::hypot(pointers_[1].x - pointers_[0].x, pointers_[1].y - pointers_[0].y); }

    void down(const PointerEvent& pe) {
        std::erase_if(pointers_, [&](const Pointer& p) { return p.id == pe.id; });
        pointers_.push_back({pe.id, pe.x, pe.y});
        if (pointers_.size() == 2 && sel_ && (mode_ == Mode::Press || mode_ == Mode::Move)) { // a pinch
            mode_ = Mode::Pinch, snapped_ = false;
            pinch_from_ = std::max(spread(), 8.0f), pinch_size_ = spot().size;
            return;
        }
        if (pointers_.size() >= 2) {
            if (mode_ != Mode::Pinch) mode_ = Mode::Ignore;
            return;
        }
        start_ = {pe.x, pe.y};
        if (const Button* b = button_at(pe.x, pe.y)) {
            mode_ = Mode::Tool, tool_ = b->id;
            return;
        }
        if (panel_.contains(pe.x, pe.y)) { // (the panel's own ground moves it)
            mode_ = Mode::Panel, grab_ = {panel_.x - pe.x, panel_.y - pe.y};
            return;
        }
        mode_ = Mode::Press;
        pressed_ = piece_at(pe.x, pe.y, pe.id ? 10.0f : 3.0f);
        if (!pressed_) return;
        sel_ = pressed_;
        const SDL_FPoint c = middle(boxes_[at()]);
        grab_ = {c.x - pe.x, c.y - pe.y};
    }

    void move(const PointerEvent& pe) {
        const auto p = std::find_if(pointers_.begin(), pointers_.end(), [&](const Pointer& q) { return q.id == pe.id; });
        if (p == pointers_.end()) return;
        p->x = pe.x, p->y = pe.y;
        if (mode_ == Mode::Pinch && pointers_.size() >= 2) return size(pinch_size_ * spread() / pinch_from_);
        if (pointers_.size() != 1) return;
        const bool far = std::hypot(pe.x - start_.x, pe.y - start_.y) > kDragStart;
        if (mode_ == Mode::Panel) {
            if (!panel_moved_ && !far) return;
            panel_moved_ = true; // (stays where it is put from now on)
            panel_.x = pe.x + grab_.x, panel_.y = pe.y + grab_.y;
            return;
        }
        if (mode_ == Mode::Press && pressed_ && far) mode_ = Mode::Move;
        if (mode_ != Mode::Move) return;
        SDL_FPoint to{pe.x + grab_.x, pe.y + grab_.y};
        snapped_ = std::fabs(to.x - w_ / 2) < kSnap;
        if (snapped_) to.x = w_ / 2;
        aim(to);
    }

    void up(App& app, const PointerEvent& pe) {
        if (!std::erase_if(pointers_, [&](const Pointer& q) { return q.id == pe.id; })) return;
        if (!pointers_.empty()) return; // (the gesture ends with its last finger)
        const Mode was = std::exchange(mode_, Mode::None);
        snapped_ = false;
        if (was == Mode::Press && !pressed_) sel_.reset();
        if (was == Mode::Move || was == Mode::Pinch) panel_placed_ = false; // (clear of where the part went)
        if (was == Mode::Tool)
            if (const Button* b = button_at(pe.x, pe.y); b && b->id == tool_) return press(app, tool_);
        sure_ = false;
    }

    // A script's mouse (App::pointer_token), which sends no events.
    void follow_script(App& app) {
        using Kind = gt3r::PointerInput::Action::Kind;
        for (const gt3r::PointerInput::Action& a : app.pointer()) {
            const auto send = [&](PointerEvent::Kind kind, float x, float y) { return PointerEvent{kind, x, y, 0}; };
            if (a.kind == Kind::Click) down(send(PointerEvent::Kind::Down, a.x, a.y)), up(app, send(PointerEvent::Kind::Up, a.x, a.y));
            else if (a.kind == Kind::Drag) down(send(PointerEvent::Kind::Down, a.sx, a.sy)), move(send(PointerEvent::Kind::Move, a.x, a.y));
            else if (a.kind == Kind::DragEnd) up(app, send(PointerEvent::Kind::Up, a.x, a.y));
        }
    }

    void press(App& app, Tool t) {
        const bool sure = std::exchange(sure_, false);
        switch (t) {
        case Tool::Chase:
        case Tool::Driver:
            if (state_.driver_view != (t == Tool::Driver)) switch_view();
            break;
        case Tool::ResetAll: // (asks once more)
            if (sure) spots_ = {}, aim_.reset(), dirty_ = true;
            else sure_ = true;
            break;
        case Tool::Done: leave(app); break;
        case Tool::Smaller: size(spot().size - kSizeStep); break;
        case Tool::Bigger: size(spot().size + kSizeStep); break;
        case Tool::Hide: hide(); break;
        case Tool::ResetOne: reset_one(); break;
        }
    }

    void leave(App& app) {
        if (std::exchange(left_, true)) return;
        app.set_hud_spots(gt7_, spots_);
        app.pop();
    }

    // --- drawing -----------------------------------------------------------------------------------------------------------------
    static void quad(Ui& ui, SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, SDL_FPoint d, SDL_FColor top, SDL_FColor bottom) {
        const SDL_Vertex v[4] = {{a, top, {0, 0}}, {b, top, {0, 0}}, {c, bottom, {0, 0}}, {d, bottom, {0, 0}}};
        const int idx[6] = {0, 1, 2, 0, 2, 3};
        SDL_RenderGeometry(ui.renderer(), nullptr, v, 4, idx, 6);
    }
    // A stand-in for the view: sky, ground and a road.
    static void draw_view(Ui& ui, const SDL_FRect& r) {
        const float hy = r.y + r.h * 0.44f, x1 = r.x + r.w, y1 = r.y + r.h, cx = r.x + r.w / 2, wide = (y1 - hy) * 1.25f, far = r.h * 0.012f;
        quad(ui, {r.x, r.y}, {x1, r.y}, {x1, hy}, {r.x, hy}, {0.20f, 0.34f, 0.53f, 1}, {0.60f, 0.69f, 0.76f, 1});
        quad(ui, {r.x, hy}, {x1, hy}, {x1, y1}, {r.x, y1}, {0.30f, 0.37f, 0.25f, 1}, {0.17f, 0.23f, 0.14f, 1});
        const float left = std::max(r.x, cx - wide), right = std::min(x1, cx + wide);
        const auto at_edge = [&](float x) { return hy + (y1 - hy) * std::min(1.0f, (std::fabs(x - cx) - far) / (wide - far)); };
        const SDL_FColor a{0.36f, 0.37f, 0.38f, 1}, b{0.20f, 0.205f, 0.215f, 1};
        quad(ui, {cx - far, hy}, {cx + far, hy}, {right, at_edge(right)}, {left, at_edge(left)}, a, b);
        if (left > cx - wide) quad(ui, {left, at_edge(left)}, {right, at_edge(right)}, {right, y1}, {left, y1}, b, b);
    }

    void draw_race(App& app, Ui& ui) {
        draw_view(ui, {0, 0, w_, float(Ui::kHeight)});
        boxes_ = {};
        if (!hud_ || !hud_->ready()) return;
        // (all shown here, the hidden ones marked)
        race::HudSpots shown = spots_;
        for (HudSpot& s : shown.at) s.hidden = false;
        if (here(HudPiece::Mirror)) {
            const SDL_FRect m = RaceHud::mirror_box(shown[HudPiece::Mirror]);
            ui.fill(m.x - 1, m.y - 1, m.w + 2, m.h + 2, Color{12, 12, 14});
            draw_view(ui, m);
            boxes_[size_t(HudPiece::Mirror)] = m;
        }
        state_.time = time_;
        state_.touch_controls = app.touch_control_bounds();
        state_.spots = &shown, state_.piece_boxes = &boxes_;
        hud_->draw(ui, state_);
        state_.spots = nullptr, state_.piece_boxes = nullptr;
    }

    void draw_marks(Ui& ui) {
        for (size_t i = 0; i < race::kHudPieces; ++i) {
            const SDL_FRect& b = boxes_[i];
            if (b.w <= 0) continue;
            const bool on = sel_ && at() == i;
            if (spots_.at[i].hidden) {
                ui.fill_round(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 3, Color{20, 20, 22, 190});
                label("Hidden", b.x + b.w / 2, b.y + b.h / 2, true, 0x80A0A0A0u, b.w);
            }
            if (!on) {
                ui.frame_round(b.x - 2, b.y - 2, b.w + 4, b.h + 4, 3, 1, Color{255, 255, 255, 70});
                continue;
            }
            ui.frame_round(b.x - 3, b.y - 3, b.w + 6, b.h + 6, 3, 1.5f, kPick);
            for (const float x : {b.x - 3, b.x + b.w + 3})
                for (const float y : {b.y - 3, b.y + b.h + 3}) ui.fill_round(x - 2.5f, y - 2.5f, 5, 5, 1, kPick);
            if (mode_ == Mode::Pinch || mode_ == Mode::Move) {
                const float cx = std::clamp(b.x + b.w / 2, 60.0f, w_ - 60), y = b.y > 24 ? b.y - 14 : b.y + b.h + 14;
                ui.fill_round(cx - 56, y - 8, 112, 16, 3, Color{20, 20, 22, 215});
                label(mode_ == Mode::Pinch ? percent(spots_.at[i].size) : std::string(race::hud_piece_name(*sel_)), cx, y, true, 0x8024B8ECu, 106);
            }
        }
    }
    static std::string percent(float s) { return std::to_string(int(std::lround(s * 100))) + "%"; }

    // A line in the menus' face, its middle at `y` (UI units).
    void label(const std::string& words, float x, float y, bool center, u32 color, float max_width) {
        const SDL_FRect c = RaceHud::canvas();
        const float k = c.h / 480.0f;
        hud_->draw_label(words, (x - c.x) / k, (y - c.y) / k + 5.5f, center, color, max_width / k);
    }

    // The panel: where it covers least of the parts and the touch controls, nearest the picture's middle; once dragged, where it was put.
    void place_panel(App& app, Ui& ui) {
        constexpr float kW = 372, kStrip = 17, kRow = 28, kPad = 6, kGap = 5, kEdge = 6;
        const float hint = ui.touch() ? 0.0f : 13.0f, h = kStrip + 2 * kRow + 3 * kPad + hint;
        if (panel_moved_) {
            panel_.x = std::clamp(panel_.x, kEdge, std::max(kEdge, w_ - kEdge - kW)), panel_.y = std::clamp(panel_.y, kEdge, float(Ui::kHeight) - kEdge - h);
        } else if (!panel_placed_ || (mode_ == Mode::None && covers_ != sel_)) {
            std::vector<SDL_FRect> blocks = app.touch_control_bounds();
            for (const SDL_FRect& b : boxes_)
                if (b.w > 0) blocks.push_back(b);
            const size_t extra = sel_ ? 3 : 0; // (the selected part's own box counts most)
            for (size_t i = 0; i < extra; ++i) blocks.push_back(boxes_[at()]);
            const auto cost = [&](float x, float y) {
                float sum = 0;
                for (const SDL_FRect& b : blocks)
                    sum += std::max(0.0f, std::min(x + kW, b.x + b.w) - std::max(x, b.x)) * std::max(0.0f, std::min(y + h, b.y + b.h) - std::max(y, b.y));
                return sum;
            };
            const float cx = (w_ - kW) / 2, cy = (float(Ui::kHeight) - h) / 2;
            float best = 1e18f, x0 = cx, y0 = cy;
            for (float y = kEdge; y <= float(Ui::kHeight) - kEdge - h; y += 4)
                for (float x = kEdge; x <= w_ - kEdge - kW; x += 4) // (a little way from the middle is as good as a little less covered)
                    if (const float c = cost(x, y) + 2 * std::hypot(x - cx, y - cy); c < best) best = c, x0 = x, y0 = y;
            panel_.x = x0, panel_.y = y0, panel_placed_ = true, covers_ = sel_;
        }
        panel_.w = kW, panel_.h = h;
        buttons_.clear();
        float y = panel_.y + kStrip + kPad, left = panel_.x + kPad, right = panel_.x + kW - kPad;
        const auto add = [&](float w, Tool id, std::string words, bool on = false) {
            buttons_.push_back({{left, y, w, kRow}, id, std::move(words), on});
            left += w + kGap;
        };
        const auto add_right = [&](float w, Tool id, std::string words) {
            right -= w;
            buttons_.push_back({{right, y, w, kRow}, id, std::move(words)});
            right -= kGap;
        };
        add(84, Tool::Chase, "Chase View", !state_.driver_view), add(84, Tool::Driver, "Driver's View", state_.driver_view);
        add_right(62, Tool::Done, "Done"), add_right(84, Tool::ResetAll, sure_ ? "Sure?" : "Reset All");
        if (!sel_) return;
        y += kRow + kPad, right = panel_.x + kW - kPad;
        add_right(62, Tool::ResetOne, "Reset"), add_right(62, Tool::Hide, spot().hidden ? "Show" : "Hide");
        add_right(30, Tool::Bigger, "+");
        right -= 40; // (the size between them)
        add_right(30, Tool::Smaller, "-");
    }

    // As the Options' own tiles: light grey under a dark brown strip.
    void draw_panel(Ui& ui) {
        const UiRect& p = panel_;
        constexpr u32 kInk = 0x80141010u, kWhite = 0x80E0E0E0u;
        ui.fill_round(p.x + 2, p.y + 3, p.w, p.h, 4, Color{0, 0, 0, 90});
        ui.fill_round(p.x, p.y, p.w, p.h, 4, Color{150, 149, 157, 244});
        ui.fill_round(p.x, p.y, p.w, 17, 4, Color{44, 35, 29});
        ui.fill(p.x, p.y + 10, p.w, 7, Color{44, 35, 29});
        label(mod_ ? "HUD Layout (used when no mod's HUD is chosen)" : gt7_ ? "HUD Layout: Gran Turismo 7 style" : "HUD Layout", p.x + 8, p.y + 8.5f, false, kWhite, p.w - 16);
        for (const Button& b : buttons_) {
            const bool held = mode_ == Mode::Tool && tool_ == b.id && pointers_.size() == 1 && b.r.contains(pointers_[0].x, pointers_[0].y);
            ui.fill_round(b.r.x + 1, b.r.y + 1.5f, b.r.w, b.r.h, 3, Color{0, 0, 0, 80});
            ui.fill_round(b.r.x, b.r.y, b.r.w, b.r.h, 3, held ? kPick : b.on ? Color{44, 35, 29} : Color{196, 195, 202});
            label(b.label, b.r.x + b.r.w / 2, b.r.y + b.r.h / 2, true, b.on && !held ? kWhite : kInk, b.r.w - 8);
        }
        const float row = p.y + 17 + 6 + 28 + 6 + 14;
        if (!sel_) {
            label(ui.touch() ? "Tap a part to choose it. Drag it to move it, pinch to size it." : "Click a part to choose it. Drag it to move it, scroll to size it.", p.x + p.w / 2, row, true, kInk, p.w - 20);
        } else {
            label(std::string(race::hud_piece_name(*sel_)), p.x + 8, row, false, kInk, 108);
            const Button &less = buttons_.back(), &more = buttons_[buttons_.size() - 2];
            label(percent(spot().size), (less.r.right() + more.r.x) / 2, row, true, kInk, 38);
        }
        if (!ui.touch()) ui.text_center_in(p.x, p.w, p.y + p.h - 14, "{L1} {R1}: part   {Arrows}: move   {L2} {R2}: size   {Square}: hide   {Circle}: reset   {Select}: view", Color{30, 26, 24});
    }

    std::optional<Bytes> course_; // (the map's file: before hud_, which reads it)
    std::unique_ptr<RaceHud> hud_;
    HudState state_;
    race::HudSpots spots_; // as edited
    std::array<SDL_FRect, race::kHudPieces> boxes_{}; // what each part shown takes of the picture
    std::optional<HudPiece> sel_, pressed_, covers_;
    std::optional<SDL_FPoint> aim_; // where the selected part's middle is wanted (settle)
    float match_ = 0;               // the width a part just taken from its first place had
    bool ready_ = false, gt7_ = false, mod_ = false, dirty_ = false, left_ = false, sure_ = false, snapped_ = false;
    double time_ = 0;
    float w_ = float(Ui::kWidth);
    Mode mode_ = Mode::None;
    Tool tool_ = Tool::Done;
    std::vector<Pointer> pointers_;
    SDL_FPoint start_{}, grab_{};
    float pinch_from_ = 1, pinch_size_ = 1;
    UiRect panel_{};
    bool panel_moved_ = false, panel_placed_ = false;
    std::vector<Button> buttons_;
};

} // namespace

std::unique_ptr<Screen> make_hud_editor_screen() { return std::make_unique<HudEditorScreen>(); }

} // namespace gt4r
