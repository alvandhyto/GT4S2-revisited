// A page's question (page.h): the game's own dialog, or a box of ours where it cannot be shown.

#include "gt4r/app/page.h"

#include "gt4r/app/app.h"
#include "gt4r/app/game_dialog.h"

#include <algorithm>
#include <cmath>

namespace gt4r {

using gt3r::Color;
using gt3r::MenuInput;
using gt3r::Ui;
using Pointer = gt3r::PointerInput::Action;
namespace colors = gt3r::colors;

PageQuestion::PageQuestion() = default;
PageQuestion::~PageQuestion() = default;

void PageQuestion::ask(Question q) {
    q_ = std::move(q);
    open_ = true, started_ = false, dialog_.reset();
    focus_ = q_.yes_first || q_.no.empty() ? menu::DialogPage::kYes : menu::DialogPage::kNo;
    for (gt3r::UiRect& r : buttons_) r = {};
    text_ = {};
}

void PageQuestion::ask(std::string title, std::vector<std::string> lines, std::string yes, std::string no, std::function<void()> on_yes) {
    Question q;
    q.title = std::move(title), q.lines = std::move(lines), q.yes = std::move(yes), q.no = std::move(no), q.on_yes = std::move(on_yes);
    ask(std::move(q));
}

void PageQuestion::close() { open_ = false, dialog_.reset(), q_ = {}; }

void PageQuestion::answer(int given) {
    const Question q = std::move(q_);
    close(); // (what it does may ask again)
    const std::function<void()>& act = given == menu::DialogPage::kYes || q.no.empty() ? q.on_yes : given == menu::DialogPage::kOther ? q.on_other : q.on_no;
    if (act) act();
}

void PageQuestion::update(App& app, double dt) {
    if (!open_) return;
    if (!started_) { // (what was pressed to get here is not an answer)
        started_ = true;
        menu::DialogText t;
        t.title = q_.title, t.yes = q_.yes, t.no = q_.no, t.other = q_.other, t.yes_first = q_.yes_first, t.warning = q_.warning;
        for (const std::string& line : q_.lines) t.message += (t.message.empty() ? "" : "\n") + line;
        if (!app.ui().landscape()) dialog_ = GameDialog::open(app, t); // (an app page's own dialog on its layout)
        return;
    }
    if (dialog_) {
        if (!dialog_->update(app, dt)) dialog_.reset(); // (ours from here)
        else if (const std::optional<int> given = dialog_->answer()) answer(*given);
        return;
    }
    if (const int given = own_update(app, dt); given >= 0) answer(given);
}

void PageQuestion::render(Ui& ui) {
    if (!open_ || !started_) return;
    if (!ui.landscape()) ui.fill(0, 0, ui.width(), ui.height(), Color{0, 0, 0, u8(q_.dim)}); // (that dialog dims by itself)
    if (dialog_) dialog_->render(ui);
    else own_render(ui);
}

// The box of ours.
std::vector<int> PageQuestion::answers() const {
    if (q_.no.empty()) return {menu::DialogPage::kYes};
    if (q_.other.empty()) return {menu::DialogPage::kNo, menu::DialogPage::kYes};
    return {menu::DialogPage::kNo, menu::DialogPage::kOther, menu::DialogPage::kYes};
}

int PageQuestion::own_update(App& app, double dt) {
    const MenuInput& m = app.menu();
    text_.tick(dt);
    const std::vector<int> all = answers();
    int at = int(std::find(all.begin(), all.end(), focus_) - all.begin());
    const bool scrolls = m.vertical() && text_.limit() > 0;
    if (scrolls) text_.jump(text_.offset() + float(m.vertical()) * 38);
    at = std::clamp(at + m.horizontal() + (scrolls ? 0 : m.vertical()), 0, int(all.size()) - 1);
    focus_ = all[size_t(at)];
    if (m.pressed(gt3r::PadButton::Triangle) || m.pressed(gt3r::PadButton::Circle)) return menu::DialogPage::kNo;
    for (const Pointer& a : app.pointer()) {
        if (text_.input(a)) continue;
        if (a.kind == Pointer::Kind::Back) return menu::DialogPage::kNo;
        for (size_t i = 0; i < all.size(); ++i) {
            if (!buttons_[i].contains(a.x, a.y)) continue;
            if (a.kind == Pointer::Kind::Hover || a.kind == Pointer::Kind::Click) focus_ = all[i];
            if (a.kind == Pointer::Kind::Click) return all[i];
        }
    }
    return m.pressed(gt3r::PadButton::Cross) ? focus_ : -1;
}

void PageQuestion::own_render(Ui& ui) {
    if (ui.landscape() && !q_.no.empty() && q_.other.empty()) // (the two answers of the app's own pages)
        return gt3r::menu_dialog(ui, q_.title, q_.lines, q_.no, q_.yes, focus_ == menu::DialogPage::kYes, buttons_[0], buttons_[1], &text_);
    const float w = std::min(ui.width() - 16, 380.0f);
    std::vector<std::string> lines;
    for (const std::string& line : q_.lines)
        for (std::string& part : Ui::wrap(line, w - 32)) lines.push_back(std::move(part));
    const float h = 70 + 12 * float(lines.size()), x = (ui.width() - w) / 2, y = (ui.height() - h) / 2;
    ui.fill_round(x, y, w, h, 6, colors::kPanel);
    ui.frame_round(x, y, w, h, 6, 1, colors::kOutline);
    ui.text(x + 16, y + 14, Ui::clip(q_.title, w - 32), q_.warning ? colors::kBad : colors::kAccent);
    for (size_t i = 0; i < lines.size(); ++i) ui.text(x + 16, y + 32 + 12 * float(i), lines[i], colors::kText);
    const std::vector<int> all = answers();
    const float bw = std::min(110.0f, (w - 32 - 16) / 3);
    for (size_t i = 0; i < all.size(); ++i) {
        buttons_[i] = {x + w - 16 - bw - float(all.size() - 1 - i) * (bw + 8), y + h - 28, bw, 18};
        ui.button(buttons_[i], all[i] == menu::DialogPage::kYes ? q_.yes : all[i] == menu::DialogPage::kNo ? q_.no : q_.other, focus_ == all[i], false);
    }
}

} // namespace gt4r
