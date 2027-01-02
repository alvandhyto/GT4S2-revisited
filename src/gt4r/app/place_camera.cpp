#include "gt4r/app/place_camera.h"

#include "base/file.h"
#include "base/log.h"
#include "gt4r/formats/db/mod_car_camera_edit.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/formats/db/specdb.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gt4r {

using gt3r::Color;
using gt3r::PadButton;
using gt3r::Ui;
using gt3r::UiRect;
namespace colors = gt3r::colors;

namespace {

// What a camera is called here, the driver's own views first.
constexpr std::pair<const char*, const char*> kNames[] = {
    {"interior", "Interior"},
    {"driver", "Driver's eye"},
    {"bonnet", "Bonnet"},
    {"roof", "Roof"},
    {"chase", "Chase"},
    {"front_bumper", "Front bumper"},
    {"rear_bumper", "Rear bumper"},
    {"driver_left", "Replay: driver, left"},
    {"driver_right", "Replay: driver, right"},
    {"roof_ahead", "Replay: roof, ahead"},
    {"roof_back", "Replay: roof, back"},
    {"side_left", "Replay: left side"},
    {"side_right", "Replay: right side"},
    {"wheel_left_ahead", "Replay: left, ahead"},
    {"wheel_right_ahead", "Replay: right, ahead"},
    {"wheel_left_back", "Replay: left, back"},
    {"wheel_right_back", "Replay: right, back"},
    {"behind", "Replay: behind"},
    {"ahead", "Replay: in front"},
};

const char* title(size_t camera) {
    for (const auto& [name, shown] : kNames)
        if (std::strcmp(name, db::kModCarCameras[camera].name) == 0) return shown;
    return db::kModCarCameras[camera].name;
}

// The in-car and chase views look by their own rules: only where they stand counts.
bool turns(size_t camera) { return db::kModCarCameras[camera].place != 0 && db::kModCarCameras[camera].place != 1; }

struct Scale {
    const char* label;
    float lo, hi, step, big;
};
// (A mod car's values go online only within 10 m: net/mod_car_package.cpp.)
Scale scale_of(int row, size_t camera) {
    const int place = db::kModCarCameras[camera].place;
    const bool outside = place == 1 || place == 18 || place == 19;
    switch (row) {
        case 1: return {"Left / right", outside ? -4.0f : -1.5f, outside ? 4.0f : 1.5f, 0.01f, 0.05f};
        case 2: return {"Height", 0.0f, outside ? 5.0f : 2.5f, 0.01f, 0.05f};
        case 3: return {"Back / forward", outside ? -10.0f : -4.0f, outside ? 10.0f : 4.0f, 0.01f, 0.05f};
        case 4: return {"Tilt", -60, 60, 0.5f, 5};
        case 5: return {"Turn", -180, 180, 0.5f, 5};
        default: return {"Lens angle", 20, 120, 1, 5};
    }
}

float value_of(const db::ModCarCamera& c, int row) {
    switch (row) {
        case 1: return -c.pos[0]; // (the file's x is to the car's left)
        case 2: return c.pos[1];
        case 3: return c.pos[2];
        case 4: return c.pitch.value_or(0);
        case 5: return c.yaw.value_or(0);
        default: return c.fov.value_or(60);
    }
}

std::string shown_value(float v, int row) {
    char t[48];
    const double a = std::fabs(double(v));
    const auto sided = [&](const char* unit, int decimals, const char* minus, const char* plus) {
        const bool zero = a < (decimals == 2 ? 0.005 : 0.05);
        std::snprintf(t, sizeof t, "%.*f%s%s%s", decimals, a, unit, zero ? "" : " ", zero ? "" : v < 0 ? minus : plus);
    };
    if (row == 1) sided(" m", 2, "left", "right");
    else if (row == 2) std::snprintf(t, sizeof t, "%.2f m", double(v));
    else if (row == 3) sided(" m", 2, "back", "forward");
    else if (row == 4) sided("\xC2\xB0", 1, "down", "up");
    else if (row == 5) sided("\xC2\xB0", 1, "left", "right");
    else std::snprintf(t, sizeof t, "%.0f\xC2\xB0", double(v));
    return t;
}

} // namespace

PlaceCamera::PlaceCamera(std::string label, race::CarVisual& v, int mount, bool spec_ii) : label_(std::move(label)) {
    v.keep_camera_places();
    for (const auto& [name, shown] : kNames)
        for (size_t i = 0; i < db::kModCarCameraCount; ++i)
            if (std::strcmp(name, db::kModCarCameras[i].name) == 0 && v.own_camera_place(i) >= 0) cameras_.push_back(i);
    // (the chase view is where most races are driven from, and not what one comes here for)
    for (size_t k = 0; k < cameras_.size(); ++k)
        if (const int p = v.own_camera_place(cameras_[k]); p == mount && p != race::DriveCamera::kChase && (!spec_ii || p != race::DriveCamera::kInCar)) at_ = k;
}

bool PlaceCamera::row_shown(int row) const { return (row != kTilt && row != kTurn && row != kLens) || turns(camera()); }

void PlaceCamera::step_row(int by) {
    do row_ = (row_ + by + kRows) % kRows;
    while (!row_shown(row_));
}

void PlaceCamera::step_camera(int by) {
    const int n = int(cameras_.size());
    at_ = size_t((int(at_) + by + n) % n);
    note_.clear(), changed_ = false;
}

void PlaceCamera::set(race::CarVisual& v, int row, float value) {
    const Scale s = scale_of(row, camera());
    value = std::clamp(std::round(value / s.step) * s.step, s.lo, s.hi);
    db::ModCarCamera c = v.own_camera(camera());
    // (the lens and the tilt as the file may hold them, whatever the body car's are)
    c.pitch = std::clamp(c.pitch.value_or(0), -60.0f, 60.0f), c.fov = std::clamp(c.fov.value_or(60), 20.0f, 120.0f);
    c.yaw = std::remainder(c.yaw.value_or(0), 360.0f);
    switch (row) {
        case kSide: c.pos[0] = -value; break;
        case kHeight: c.pos[1] = value; break;
        case kAlong: c.pos[2] = value; break;
        case kTilt: c.pitch = value; break;
        case kTurn: c.yaw = value; break;
        case kLens: c.fov = value; break;
        default: return;
    }
    v.set_own_camera(camera(), c);
    changed_ = true;
    note_.clear();
}

void PlaceCamera::add(race::CarVisual& v, int row, float by) { set(v, row, value_of(v.own_camera(camera()), row) + by); }

void PlaceCamera::save(App& app, const race::CarVisual& v) {
    db::SpecDb* sdb = app.db();
    const db::ModCarDef* def = sdb ? sdb->mod_cars().def(label_) : nullptr;
    const std::optional<gt3r::Bytes> file = def ? gt3r::read_host_file(def->file) : std::nullopt;
    if (!file) {
        note_ = "The car's file could not be read.";
        return;
    }
    const std::string text = db::with_mod_car_camera(std::string_view(reinterpret_cast<const char*>(file->data()), file->size()), camera(), v.own_camera(camera()));
    std::string error;
    const std::optional<db::ModCarDef> read = db::parse_mod_car(text, &error);
    if (!read || !read->cameras[camera()]) {
        LOG_WARN("Place camera: %s: not saved: %s", def->file.c_str(), error.c_str());
        note_ = "Not saved: this place is out of range.";
        return;
    }
    if (!gt3r::write_host_file(def->file, gt3r::ByteSpan(reinterpret_cast<const gt3r::u8*>(text.data()), text.size()))) {
        LOG_WARN("Place camera: %s could not be written", def->file.c_str());
        note_ = "The car's file could not be written.";
        return;
    }
    LOG_INFO("Place camera: %s: camera_%s = %s", def->file.c_str(), db::kModCarCameras[camera()].name, db::mod_car_camera_value(camera(), *read->cameras[camera()]).c_str());
    sdb->set_mod_car_camera(label_, camera(), *read->cameras[camera()]);
    changed_ = false;
    note_ = "Saved to " + def->file.substr(def->file.find_last_of("/\\") + 1);
}

bool PlaceCamera::choose(App& app, race::CarVisual& v, int row) {
    if (row == kCamera) step_camera(1);
    else if (row == kSave) save(app, v);
    else if (row == kReset) {
        v.restore_own_camera(camera());
        changed_ = false;
        note_ = "As it was when you opened this.";
    }
    return row != kDone;
}

bool PlaceCamera::update(App& app, const gt3r::MenuInput& m, race::CarVisual& v) {
    if (cameras_.empty()) return false;
    using Kind = gt3r::PointerInput::Action::Kind;
    const auto under = [](const std::vector<std::pair<int, UiRect>>& areas, float x, float y) {
        for (const auto& [row, r] : areas)
            if (r.contains(x, y)) return row;
        return -1;
    };
    const auto slide = [&](int row, float x) {
        for (const auto& [id, r] : sliders_)
            if (id == row) {
                const Scale s = scale_of(row, camera());
                set(v, row, s.lo + std::clamp((x - r.x) / r.w, 0.0f, 1.0f) * (s.hi - s.lo));
                return;
            }
    };
    for (const gt3r::PointerInput::Action& a : app.pointer()) {
        if (a.kind == Kind::Back) return false;
        if (a.kind == Kind::Click) {
            const int row = under(rows_, a.x, a.y);
            if (row < 0) continue;
            row_ = row;
            if (row == kCamera) {
                const auto r = std::find_if(rows_.begin(), rows_.end(), [](const auto& e) { return e.first == int(kCamera); });
                step_camera(a.x < r->second.x + r->second.w / 2 ? -1 : 1);
                return true; // (the other camera's rows are not drawn yet)
            }
            if (under(sliders_, a.x, a.y) == row) slide(row, a.x);
            else if (row >= kSave && !choose(app, v, row)) return false;
        } else if (a.kind == Kind::Drag) {
            if (dragged_ < 0) dragged_ = under(sliders_, a.sx, a.sy);
            if (dragged_ >= 0) row_ = dragged_, slide(dragged_, a.x);
        } else if (a.kind == Kind::DragEnd) dragged_ = -1;
    }
    if (m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle) || m.pressed(PadButton::Start) || m.pressed(PadButton::L3)) return false;
    if (m.vertical()) step_row(m.vertical());
    if (const int h = m.horizontal()) {
        if (row_ == kCamera) step_camera(h);
        else if (row_ >= kSide && row_ <= kLens) {
            const Scale s = scale_of(row_, camera());
            add(v, row_, float(h) * (m.held(PadButton::L1) || m.held(PadButton::R1) ? s.big : s.step));
        }
    }
    if (m.pressed(PadButton::Cross) && (row_ == kCamera || row_ >= kSave)) return choose(app, v, row_);
    return true;
}

void PlaceCamera::render(Ui& ui, const race::CarVisual& v) const {
    rows_.clear(), sliders_.clear();
    if (cameras_.empty()) return;
    const db::ModCarCamera c = v.own_camera(camera());
    const float w = 196, line = ui.touch() ? 30.0f : 24.0f, small = ui.touch() ? 26.0f : 20.0f, pad = 10;
    int lines = 0;
    for (int r = kSide; r <= kLens; ++r) lines += row_shown(r);
    const float h = 24 + small + 4 + line * float(lines) + (small + 2) * 2 + 42;
    const float x = ui.safe().right() - w - 8, y = std::max(4.0f, (ui.height() - h) / 2);
    ui.fill_round(x, y, w, h, 6, Color{12, 14, 20, 215});
    ui.touch_first({x, y, w, h}); // (before the on-screen controls)
    ui.text(x + pad, y + 8, "Place camera", colors::kAccent);
    float at = y + 24;
    const auto focus = [&](int row, float height) {
        const UiRect r{x + 4, at, w - 8, height};
        if (row_ == row) ui.fill_round(r.x, r.y, r.w, r.h, 4, Color{255, 255, 255, 28});
        rows_.push_back({row, r});
    };
    focus(kCamera, small);
    ui.text(x + pad, at + (small - 8) / 2, "<", row_ == kCamera ? colors::kAccent : colors::kDim);
    ui.text_center_in(x + pad, w - 2 * pad, at + (small - 8) / 2, title(camera()), colors::kText);
    ui.text_right(x + w - pad, at + (small - 8) / 2, ">", row_ == kCamera ? colors::kAccent : colors::kDim);
    at += small + 4;
    for (int row = kSide; row <= kLens; ++row) {
        if (!row_shown(row)) continue;
        const Scale s = scale_of(row, camera());
        const float value = value_of(c, row), cy = at + line - 7;
        focus(row, line - 1);
        ui.text(x + pad, at + 3, s.label, row_ == row ? colors::kText : colors::kDim);
        ui.text_right(x + w - pad, at + 3, shown_value(value, row), colors::kText);
        ui.slider(x + pad, cy, w - 2 * pad, std::clamp((value - s.lo) / (s.hi - s.lo), 0.0f, 1.0f), row_ == row);
        sliders_.push_back({row, UiRect{x + pad, at + line / 2 - 1, w - 2 * pad, line / 2}});
        at += line;
    }
    const auto button = [&](int row, float bx, float bw, const char* text, bool primary) {
        const UiRect r{bx, at, bw, small};
        ui.button(r, text, row_ == row, false, primary);
        rows_.push_back({row, r});
    };
    at += 2;
    button(kSave, x + pad, w - 2 * pad, "Save to car", true);
    at += small + 2;
    const float half = (w - 2 * pad - 4) / 2;
    button(kReset, x + pad, half, "Reset", false);
    button(kDone, x + pad + half + 4, half, "Done", false);
    at += small + 4;
    const std::string note = !note_.empty() ? note_ : changed_ ? "Not saved: kept for this race only." : std::string();
    ui.text(x + pad, at, Ui::elide(note, w - 2 * pad), colors::kAccent);
    ui.text(x + pad, at + 13, Ui::elide(ui.touch() ? std::string("Drag a slider to move it") : Ui::expand_prompts("{Left/Right} move   {R1} bigger steps"), w - 2 * pad), colors::kDim);
}

} // namespace gt4r
