#include "gt4r/app/run_picker.h"

#include "app/landscape.h"
#include "base/log.h"
#include "gt4r/app/page.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/formats/course/course_file.h"
#include "gt4r/formats/course/runway.h"
#include "gt4r/formats/course/runway_gtrw.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/race/race_display.h"
#include "gt4r/race/start_rule.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gt4r {

namespace {

constexpr float kShortest = 200; // metres: the shortest run
constexpr float kApart = 50;     // metres from a lap's finish on to its start

float wrap(float v) {
    v -= std::floor(v);
    return v >= 1 ? 0 : v;
}

} // namespace

std::string run_distance(float metres) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f km", double(metres) / 1000);
    return text;
}

RoadLine::Point RoadLine::place(float at) const {
    if (points.empty()) return {};
    const auto next = std::upper_bound(points.begin(), points.end(), at, [](float v, const Point& p) { return v < p.at; });
    // (between a lap's last checkpoint and its first)
    if (next == points.begin() || next == points.end()) {
        if (open) return next == points.begin() ? points.front() : points.back();
        const Point &a = points.back(), &b = points.front();
        const float gap = b.at + 1 - a.at, t = gap > 0 ? (at < b.at ? at + 1 - a.at : at - a.at) / gap : 0;
        return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t), std::lerp(a.wx, b.wx, t), std::lerp(a.wz, b.wz, t), at};
    }
    const Point &a = *(next - 1), &b = *next;
    const float t = b.at > a.at ? (at - a.at) / (b.at - a.at) : 0;
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t), std::lerp(a.wx, b.wx, t), std::lerp(a.wz, b.wz, t), at};
}

float RoadLine::nearest_world(float wx, float wz) const {
    float best = INFINITY, at = 0;
    for (const Point& p : points)
        if (const float d = (p.wx - wx) * (p.wx - wx) + (p.wz - wz) * (p.wz - wz); d < best) best = d, at = p.at;
    return at;
}

float RoadLine::run_m(float start, float finish) const {
    const float d = finish - start;
    return (d > 0 || open ? d : d + 1) * length_m;
}

RoadLine RoadLine::read(App& app, const std::string& course) {
    RoadLine out;
    if (course.empty() || !app.vfs()) return out;
    try {
        auto file = app.vfs()->read("crs/" + course);
        if (!file) file = app.vfs()->read(course[0] == '_' ? "crs/" + course.substr(1) : "crs/_" + course);
        if (!file) return out;
        const auto cf = course::CourseFile::parse(*file);
        const auto road = course::course_road(cf, *file);
        if (!road || !(road->length > 0)) return out;
        race::CourseMap map;
        try {
            map = race::CourseMap::parse(cf.section(*file, course::kSlotMiniMap));
        } catch (const std::exception&) {
            // (the road as it lies, then)
        }
        out.length_m = road->length;
        if (app.db()) out.open = race::course_start(*app.db(), course).way == 1;
        for (const auto& c : road->checkpoints) {
            if (!(c.v >= 0) || c.v > road->length) continue;
            Point p;
            p.wx = p.x = c.middle.x, p.wz = p.y = c.middle.z;
            p.at = std::min(c.v / road->length, 1.0f);
            if (map.valid()) map.map(p.wx, p.wz, p.x, p.y);
            out.points.push_back(p);
        }
        std::stable_sort(out.points.begin(), out.points.end(), [](const Point& a, const Point& b) { return a.at < b.at; });
        float area = 0;
        for (size_t i = 0; i < out.points.size(); ++i) {
            const Point &a = out.points[i], &b = out.points[(i + 1) % out.points.size()];
            area += a.x * b.y - b.x * a.y;
        }
        out.clockwise = area > 0;
    } catch (const std::exception& e) {
        LOG_WARN("Start and finish: %s: %s", course.c_str(), e.what());
        out.points.clear();
    }
    return out;
}

std::string other_direction(App& app, const std::string& course) {
    if (!app.db() || course.empty()) return {};
    const std::string other = course.starts_with("r_") ? course.substr(2) : "r_" + course;
    return race::course_start(*app.db(), other).known ? other : std::string{};
}

bool can_run(App& app, const std::string& course) {
    if (!app.db()) return false;
    const auto s = race::course_start(*app.db(), course);
    return s.known && s.way != 2 && !s.strip;
}

bool open_road(App& app, const std::string& course) {
    const db::SpecDb::ModCourse* c = app.db() ? app.db()->mod_course(course) : nullptr;
    return c && c->open_road;
}

RaceRun first_run(App& app, const std::string& course) {
    if (!open_road(app, course)) return {course, 0, .5f};
    const float length = RoadLine::read(app, course).length_m;
    if (!(length > 0)) return {course, -1, -1};
    const db::SpecDb::ModCourse& c = *app.db()->mod_course(course);
    const float start = c.open_start >= 0 && c.open_start < length ? c.open_start : 0;
    const float finish = c.open_finish > start && c.open_finish <= length ? c.open_finish : length - std::min(150.0f, (length - start) * 0.1f);
    return {course, start / length, finish / length};
}

namespace {

class RunScreen final : public Screen {
public:
    RunScreen(App& app, std::string origin, std::function<std::string(const std::string&)> title_of, RaceRun now, std::function<void(const RaceRun&)> chosen)
        : origin_(std::move(origin)), title_of_(std::move(title_of)), name_(title_of_(now.course)), run_(std::move(now)), chosen_(std::move(chosen)) {
        line_ = RoadLine::read(app, run_.course);
        other_ = other_direction(app, run_.course);
        settle(false);
        first_ = run_;
    }

    bool landscape_ui() const override { return !NativePage::on(); }
    bool follows_aspect() const override { return NativePage::on(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }

    void update(App& app, double dt) override {
        if (NativePage::ready(app)) {
            native(app, dt);
            if (NativePage::on()) return;
        }
        const MenuInput& m = app.menu();
        const auto sound = [&](const char* s) {
            if (auto* audio = app.sound()) audio->menu().play(s);
        };
        bool back = m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle), done = m.pressed(PadButton::Cross) || m.pressed(PadButton::Start);
        bool turn = m.pressed(PadButton::Square);
        if (m.vertical()) finish_ = !finish_, sound("cursor");
        for (const auto& a : app.pointer()) {
            using Kind = gt3r::MenuAction::Kind;
            if (a.kind == Kind::Click) {
                if (done_button_.contains(a.x, a.y)) done = true;
                else if (turn_button_.contains(a.x, a.y)) turn = true;
                else if (point_button_[0].contains(a.x, a.y)) finish_ = false;
                else if (point_button_[1].contains(a.x, a.y)) finish_ = true;
                else if (map_.contains(a.x, a.y)) {
                    // A tap sets the chosen point; the next tap sets the other.
                    if (put(a.x, a.y)) finish_ = !finish_;
                }
            } else if (a.kind == Kind::Drag && !a.canceled && map_.contains(a.sx, a.sy)) put(a.x, a.y);
        }
        move(m, dt);
        if (turn && turn_round(app)) sound("cursor");
        if (done && line_.valid()) {
            chosen_(run_);
            app.pop();
        } else if (back || done) app.pop();
    }

    void render(App& app, Ui& ui) override {
        if (NativePage::on()) return native_.render(app, ui);
        const auto safe = ui.safe();
        const auto& palette = ui.palette();
        const bool pad = ui.menu_device() == gt3r::MenuDevice::Controller;
        done_button_ = {safe.right() - 112, safe.y, 108, ui.header_height()};
        gt3r::UiRect back;
        gt3r::menu_header(ui, origin_, "Start and finish", pad ? nullptr : &back, "Back", done_button_.x);
        app.set_back_button(back);
        gt3r::menu_button(ui, done_button_, "Done", false, true);
        auto area = gt3r::menu_body(ui);
        const float w = std::clamp(area.w * .34f, 170.0f, 320.0f);
        const gt3r::UiRect side{area.x, area.y, w, area.h};
        map_ = {area.x + w + 8, area.y + 8, area.w - w - 16, area.h - 16};
        if (!line_.valid()) {
            point_button_[0] = point_button_[1] = turn_button_ = {};
            gt3r::menu_note(ui, map_, "This track has no map to choose points on.", true);
            return ui.footer("{Triangle} Back");
        }
        const float row = ui.touch() ? 50.0f : 38.0f;
        float y = side.y + 10;
        ui.label({side.x + 12, y, side.w - 20, 24}, name_, 18, palette.bright, 0, gt3r::FontFace::Title);
        y += 32;
        point_button_[0] = {side.x + 8, y, side.w - 12, row}, y += row + 2;
        point_button_[1] = {side.x + 8, y, side.w - 12, row}, y += row + 2;
        gt3r::menu_row(ui, point_button_[0], "Start", run_distance(run_.start * line_.length_m), !finish_);
        gt3r::menu_row(ui, point_button_[1], "Finish", run_distance(run_.finish * line_.length_m), finish_);
        turn_button_ = {};
        const std::string way = line_.clockwise ? "Clockwise" : "Counterclockwise";
        if (!line_.open) {
            const gt3r::UiRect r{side.x + 8, y, side.w - 12, row};
            gt3r::menu_row(ui, r, "Direction", way, false, false, !other_.empty());
            if (!other_.empty()) turn_button_ = r;
            y += row + 2;
        }
        y += 8;
        const auto text = [&](const std::string& t, gt3r::Color c) {
            for (const auto& l : Ui::wrap(t, (side.w - 24) * Ui::kBodyEm / 15)) {
                if (y + 19 > side.bottom()) return;
                ui.label({side.x + 12, y, side.w - 20, 19}, l, 15, c);
                y += 19;
            }
            y += 5;
        };
        text("Race length  " + run_distance(line_.run_m(run_.start, run_.finish)), palette.bright);
        if (!line_.open && other_.empty()) text("This track can only be raced in this direction.", palette.muted);
        draw_map(ui, palette.panel, palette.muted);
        ui.footer("{Up/Down} Start or finish   {Left/Right} Move" + std::string(other_.empty() ? "" : "   {Square} Direction") + "   {Cross} Done   {Triangle} Back");
    }

private:
    // On the game's own page (app/rspec_face.h): the two points and the direction, the map under them in the page's place for a
    // drawing. Going back keeps what is chosen, as on the creators' other pages.
    void native(App& app, double dt) {
        NativePage::Look l;
        l.place = "run", l.title = "Start and Finish", l.side = name_;
        rows_.rows.clear();
        if (!line_.valid()) {
            l.empty = "This track has no map to choose points on.";
            if (native_.update(app, dt, l, rows_).back) app.pop();
            return;
        }
        for (const auto& a : app.pointer()) {
            using Kind = gt3r::MenuAction::Kind;
            // A tap sets the chosen point and goes on to the other.
            if (a.kind == Kind::Click && map_.contains(a.x, a.y)) put(a.x, a.y), finish_ = !finish_, rows_.selected = finish_;
            else if (a.kind == Kind::Drag && !a.canceled && map_.contains(a.sx, a.sy)) put(a.x, a.y), rows_.selected = finish_;
        }
        if (rows_.selected == 0 || rows_.selected == 1) finish_ = rows_.selected == 1, move(app.menu(), dt);
        const auto point = [&](const char* label, bool finish) {
            PageRow& r = rows_.rows.emplace_back();
            const float at = finish ? run_.finish : run_.start;
            r.kind = PageRow::Kind::Slider, r.label = label, r.value = run_distance(at * line_.length_m), r.fraction = at;
            r.change = [](int) {}; // (move(): faster while held)
            r.slide = [this, finish](float to) { (finish ? run_.finish : run_.start) = to, settle(finish); };
            r.help = std::string("Where the race ") + (finish ? "finishes" : "starts") + ": left and right move it, or choose a place on the map.";
        };
        point("Start", false), point("Finish", true);
        // (always a third row: the drawing's place is under three)
        if (!line_.open && !other_.empty()) {
            rows_.choice("Direction", {"Clockwise", "Counterclockwise"}, line_.clockwise ? 0 : 1, [this, &app](size_t to) {
                if ((to == 0) != line_.clockwise) turn_round(app);
            }).help = "Which way round the track the race is driven.";
        } else {
            rows_.info("Direction", line_.open ? "Start to finish" : line_.clockwise ? "Clockwise" : "Counterclockwise").help =
                line_.open ? "This road is driven one way only." : "This track can only be raced in this direction.";
        }
        l.window = "Race length  " + run_distance(line_.run_m(run_.start, run_.finish));
        l.graph = true;
        l.paint = [this](App&, Ui& ui, const std::string& place, const gt3r::UiRect& r) {
            if (place != "graph") return;
            map_ = {r.x + 6, r.y + 6, r.w - 12, r.h - 12};
            draw_map(ui, {34, 34, 38, 255}, {150, 150, 156, 255});
        };
        if (!native_.update(app, dt, l, rows_).back) return;
        if (run_.course != first_.course || run_.start != first_.start || run_.finish != first_.finish) chosen_(run_);
        app.pop();
    }

    // The chosen point along the road with left and right.
    void move(const MenuInput& m, double dt) {
        if (!line_.valid()) return;
        // Held: a slow start, then faster.
        const int held = (m.held(PadButton::Right) ? 1 : 0) - (m.held(PadButton::Left) ? 1 : 0);
        if (held != way_) way_ = held, time_ = 0;
        else if (held) time_ += float(dt);
        float metres = 0;
        if (const int step = m.horizontal(); step && time_ < 0.5f) metres = float(step) * 20;
        if (held && time_ >= 0.5f) metres = float(held) * std::min(200 + (time_ - 0.5f) * 500, 1500.0f) * float(dt);
        if (metres == 0) return;
        (finish_ ? run_.finish : run_.start) += metres / line_.length_m;
        settle(finish_, metres < 0 ? -1 : 1);
    }

    // The same two places, driven the other way round.
    bool turn_round(App& app) {
        if (other_.empty()) return false;
        const auto a = line_.place(run_.start), b = line_.place(run_.finish);
        RoadLine next = RoadLine::read(app, other_);
        if (!next.valid()) return false;
        line_ = std::move(next);
        std::swap(run_.course, other_);
        name_ = title_of_(run_.course);
        run_.start = line_.nearest_world(a.wx, a.wz), run_.finish = line_.nearest_world(b.wx, b.wz);
        settle(true);
        return true;
    }

    // Keep the point just moved (`finish`: the finish) and the other a race apart; `step`: the way it was going.
    void settle(bool finish, int step = 0) {
        if (!line_.valid()) return;
        const float least = std::min(kShortest / line_.length_m, 0.5f);
        float &a = run_.start, &b = run_.finish;
        if (line_.open) {
            constexpr float kEnd = 0.9999f; // (1 is the start line in the event file)
            if (finish) b = std::clamp(b, a + least, std::max(a + least, kEnd));
            else a = std::clamp(a, 0.0f, std::max(0.0f, b - least));
            b = std::clamp(b, least, kEnd), a = std::clamp(a, 0.0f, b - least);
            return;
        }
        a = wrap(a), b = wrap(b);
        const float most = 1 - std::min(kApart / line_.length_m, 0.25f), run = wrap(b - a);
        if (run >= least && run <= most) return;
        // Held at the other point, whichever side it came from (a tap: the nearer).
        const bool behind = step ? (finish ? step > 0 : step < 0) : run > most;
        const float keep = behind ? most : least;
        if (finish) b = wrap(a + keep);
        else a = wrap(b - keep);
    }

    struct View {
        float x = 0, y = 0, scale = 1;
        SDL_FPoint at(const RoadLine::Point& p) const { return {x + p.x * scale, y + p.y * scale}; }
    };
    View view() const {
        float x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
        for (const auto& p : line_.points) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
        constexpr float kEdge = 26;
        View v;
        v.scale = std::min((map_.w - 2 * kEdge) / std::max(x1 - x0, 1e-3f), (map_.h - 2 * kEdge) / std::max(y1 - y0, 1e-3f));
        v.x = map_.x + map_.w / 2 - (x0 + x1) / 2 * v.scale, v.y = map_.y + map_.h / 2 - (y0 + y1) / 2 * v.scale;
        return v;
    }
    bool put(float x, float y) {
        if (!line_.valid() || map_.w <= 0) return false;
        const View v = view();
        float best = INFINITY, at = 0;
        const size_t n = line_.points.size();
        for (size_t i = 0; i + (line_.open ? 1 : 0) < n; ++i) {
            const auto &p = line_.points[i], &q = line_.points[(i + 1) % n];
            const SDL_FPoint a = v.at(p), b = v.at(q);
            const float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
            const float t = len > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / len, 0.0f, 1.0f) : 0;
            const float ex = a.x + t * dx - x, ey = a.y + t * dy - y, d = ex * ex + ey * ey;
            if (d < best) best = d, at = p.at + t * (q.at + (i + 1 == n ? 1.0f : 0.0f) - p.at);
        }
        (finish_ ? run_.finish : run_.start) = line_.open ? at : wrap(at);
        settle(finish_);
        return true;
    }

    static void stroke(Ui& ui, const std::vector<SDL_FPoint>& line, float width, gt3r::Color c) {
        const SDL_FColor color{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
        std::vector<SDL_Vertex> v;
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            const SDL_FPoint a = line[i], b = line[i + 1];
            const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
            if (len < 1e-4f) continue;
            const float nx = -dy / len * width / 2, ny = dx / len * width / 2;
            const SDL_Vertex q[4] = {{{a.x + nx, a.y + ny}, color, {}}, {{a.x - nx, a.y - ny}, color, {}},
                                     {{b.x + nx, b.y + ny}, color, {}}, {{b.x - nx, b.y - ny}, color, {}}};
            for (int k : {0, 1, 2, 2, 1, 3}) v.push_back(q[k]);
        }
        if (!v.empty()) SDL_RenderGeometry(ui.renderer(), nullptr, v.data(), int(v.size()), nullptr, 0);
        for (const auto& p : line) ui.fill_circle(p.x, p.y, width / 2, c);
    }
    void draw_map(Ui& ui, gt3r::Color ground, gt3r::Color way) {
        ui.fill(map_.x, map_.y, map_.w, map_.h, ground);
        const View v = view();
        std::vector<SDL_FPoint> road, run;
        for (const auto& p : line_.points) road.push_back(v.at(p));
        if (!line_.open) road.push_back(road.front());
        // The part driven, from the start on.
        const float span = line_.run_m(run_.start, run_.finish) / line_.length_m;
        run.push_back(v.at(line_.place(run_.start)));
        const size_t n = line_.points.size();
        const size_t first = size_t(std::upper_bound(line_.points.begin(), line_.points.end(), run_.start, [](float a, const auto& p) { return a < p.at; }) - line_.points.begin());
        for (size_t i = 0; i < n; ++i) {
            const auto& p = line_.points[(first + i) % n];
            const float d = line_.open ? p.at - run_.start : wrap(p.at - run_.start);
            if (d <= 0) continue;
            if (d >= span) break;
            run.push_back(v.at(p));
        }
        run.push_back(v.at(line_.place(run_.finish)));
        stroke(ui, road, 5, way);
        stroke(ui, run, 5, gt3r::colors::kAccent);
        // Arrows along the run: the way it is driven.
        float walked = 0, next = 45;
        for (size_t i = 0; i + 1 < run.size(); ++i) {
            const SDL_FPoint a = run[i], b = run[i + 1];
            const float len = std::hypot(b.x - a.x, b.y - a.y);
            for (; len > 0 && next <= walked + len; next += 90) {
                const float t = (next - walked) / len, dx = (b.x - a.x) / len, dy = (b.y - a.y) / len;
                const SDL_FPoint c{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
                const SDL_FColor white{1, 1, 1, 1};
                const SDL_Vertex tri[3] = {{{c.x + dx * 8, c.y + dy * 8}, white, {}}, {{c.x - dx * 5 - dy * 6, c.y - dy * 5 + dx * 6}, white, {}},
                                           {{c.x - dx * 5 + dy * 6, c.y - dy * 5 - dx * 6}, white, {}}};
                SDL_RenderGeometry(ui.renderer(), nullptr, tri, 3, nullptr, 0);
            }
            walked += len;
        }
        const SDL_FPoint s = v.at(line_.place(run_.start)), f = v.at(line_.place(run_.finish));
        const auto ring = [&](SDL_FPoint p, bool on) {
            ui.fill_circle(p.x, p.y, on ? 14 : 11, on ? gt3r::Color{255, 255, 255, 255} : gt3r::Color{10, 10, 12, 255});
        };
        ring(f, finish_);
        ui.fill(f.x - 7, f.y - 7, 14, 14, {245, 245, 245, 255});
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                if ((i + j) % 2) ui.fill(f.x - 7 + 3.5f * float(i), f.y - 7 + 3.5f * float(j), 3.5f, 3.5f, {15, 15, 18, 255});
        ring(s, !finish_);
        ui.fill_circle(s.x, s.y, 9, gt3r::colors::kGood);
    }

    std::string origin_;
    std::function<std::string(const std::string&)> title_of_; // a course's name, as the page that opened this one shows it
    std::string name_;
    RaceRun run_, first_; // (first_: as it was given)
    std::function<void(const RaceRun&)> chosen_;
    RoadLine line_;
    std::string other_;
    bool finish_ = false;
    NativePage native_;
    PageRows rows_;
    int way_ = 0;
    float time_ = 0;
    gt3r::UiRect map_{}, done_button_{}, turn_button_{}, point_button_[2]{};
};

} // namespace

std::unique_ptr<Screen> make_run_picker(App& app, std::string origin, std::function<std::string(const std::string&)> course_name, RaceRun now, std::function<void(const RaceRun&)> chosen) {
    return std::make_unique<RunScreen>(app, std::move(origin), std::move(course_name), std::move(now), std::move(chosen));
}

} // namespace gt4r
