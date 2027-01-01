#include "gt4r/app/star_row.h"

#include "gt4r/app/app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace gt4r {

using gt3r::Color;
using gt3r::PadButton;
using gt3r::Ui;
using gt3r::UiRect;
namespace colors = gt3r::colors;
using Pointer = gt3r::PointerInput::Action;

namespace {

constexpr Color kFull{255, 196, 40}, kEmpty{104, 104, 112};

// A white star in a square of `side` pixels, its edges smooth.
std::vector<u32> star(int side) {
    std::array<std::array<float, 2>, 10> p{};
    for (int i = 0; i < 10; ++i) {
        const float a = float(i) * std::numbers::pi_v<float> / 5, r = i % 2 ? 0.215f : 0.48f;
        p[size_t(i)] = {0.5f + r * std::sin(a), 0.525f - r * std::cos(a)};
    }
    const auto inside = [&p](float x, float y) {
        bool in = false;
        for (size_t i = 0, j = 9; i < 10; j = i++)
            if ((p[i][1] > y) != (p[j][1] > y) && x < (p[j][0] - p[i][0]) * (y - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0]) in = !in;
        return in;
    };
    constexpr int kFine = 4;
    std::vector<u32> out(size_t(side) * size_t(side));
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            u32 n = 0;
            for (int k = 0; k < kFine * kFine; ++k)
                n += inside((float(x) + (float(k % kFine) + 0.5f) / kFine) / float(side), (float(y) + (float(k / kFine) + 0.5f) / kFine) / float(side));
            const u8 rgba[4] = {255, 255, 255, u8(n * 255 / (kFine * kFine))};
            std::copy(rgba, rgba + 4, reinterpret_cast<u8*>(&out[size_t(y) * size_t(side) + size_t(x)]));
        }
    return out;
}

} // namespace

StarRow::~StarRow() {
    for (SDL_Texture* t : {small_, large_})
        if (t) SDL_DestroyTexture(t);
}

SDL_Texture* StarRow::texture(SDL_Renderer* r, bool large) {
    SDL_Texture*& t = large ? large_ : small_;
    if (t) return t;
    const int side = large ? 128 : 32;
    if (!(t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, side, side))) return nullptr;
    const std::vector<u32> pixels = star(side);
    SDL_UpdateTexture(t, nullptr, pixels.data(), side * 4);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}

void StarRow::draw(Ui& ui, float x, float y, float size, float stars) {
    SDL_Texture* t = texture(ui.renderer(), size > 16);
    if (!t) return;
    const float side = size > 16 ? 128 : 32;
    const auto part = [&](int i, float from, float to, Color c) {
        if (to <= from) return;
        const SDL_FRect src{side * from, 0, side * (to - from), side}, dst{x + size * (float(i) + from), y, size * (to - from), size};
        SDL_SetTextureColorMod(t, c.r, c.g, c.b);
        SDL_RenderTexture(ui.renderer(), t, &src, &dst);
    };
    for (int i = 0; i < 5; ++i) {
        const float full = std::clamp(stars - float(i), 0.0f, 1.0f);
        part(i, 0, full, kFull), part(i, full, 1, kEmpty);
    }
}

void RateBox::ask(std::string name, int now, std::function<void(int)> give) {
    open_ = fresh_ = true, name_ = std::move(name), had_ = stars_ = now, give_ = std::move(give);
    box_ = stars_at_ = save_ = remove_ = cancel_ = {};
}

void RateBox::give(int stars) {
    open_ = false;
    if (const auto f = std::move(give_); f && stars != had_) f(stars);
}

void RateBox::update(App& app) {
    if (!open_ || std::exchange(fresh_, false)) return; // (what was pressed to get here is no answer)
    const MenuInput& m = app.menu();
    if (const int by = m.horizontal()) stars_ = std::clamp(stars_ + by, 1, 5);
    if (m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) return void(open_ = false);
    if (m.pressed(PadButton::Square) && had_) return give(0);
    if (m.pressed(PadButton::Cross) && stars_) return give(stars_);
    for (const Pointer& a : app.pointer()) {
        const bool click = a.kind == Pointer::Kind::Click;
        if (a.kind == Pointer::Kind::Back) return void(open_ = false);
        if (!click && a.kind != Pointer::Kind::Hover) continue;
        if (stars_at_.w > 0 && stars_at_.contains(a.x, a.y)) {
            stars_ = std::clamp(int((a.x - stars_at_.x) * 5 / stars_at_.w) + 1, 1, 5);
            if (click) return give(stars_);
        } else if (click) {
            if (save_.contains(a.x, a.y) && stars_) return give(stars_);
            if (remove_.contains(a.x, a.y) && had_) return give(0);
            if (cancel_.contains(a.x, a.y) || (box_.w > 0 && !box_.contains(a.x, a.y))) return void(open_ = false);
        }
    }
}

void RateBox::render(Ui& ui, StarRow& row) {
    if (!open_) return;
    constexpr float kStar = 40;
    ui.fill(0, 0, ui.width(), ui.height(), Color{0, 0, 0, 130});
    const float w = 300, h = 142, x = (ui.width() - w) / 2, y = (ui.height() - h) / 2;
    box_ = {x, y, w, h};
    ui.fill_round(x, y, w, h, 6, colors::kPanel);
    ui.frame_round(x, y, w, h, 6, 1, colors::kOutline);
    ui.text_center_in(x, w, y + 12, had_ ? "Change your rating" : "Rate this mod", colors::kAccent);
    ui.text_center_in(x, w, y + 27, Ui::elide(name_, w - 24), colors::kText);
    stars_at_ = {x + (w - StarRow::width(kStar)) / 2, y + 42, StarRow::width(kStar), kStar};
    row.draw(ui, stars_at_.x, stars_at_.y, kStar, float(stars_));
    ui.text_center_in(x, w, y + 89, !stars_ ? "Choose 1 to 5 stars" : std::to_string(stars_) + (stars_ == 1 ? " star" : " stars"), colors::kDim);
    const int count = had_ ? 3 : 2;
    const float bw = 84, gap = 8, from = x + (w - float(count) * bw - float(count - 1) * gap) / 2;
    save_ = {from, y + h - 30, bw, 20}, cancel_ = {from + (bw + gap) * float(count - 1), y + h - 30, bw, 20};
    remove_ = had_ ? UiRect{from + bw + gap, y + h - 30, bw, 20} : UiRect{};
    ui.button(save_, "{Cross}  Save", stars_ > 0, false);
    if (had_) ui.button(remove_, "{Square}  Remove", false, false);
    ui.button(cancel_, "{Triangle}  Cancel", false, false);
}

} // namespace gt4r
