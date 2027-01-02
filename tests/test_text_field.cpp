// The text fields of the app's own pages (src/gt4r/app/text_field.h): the game's keyboard tapped key by key, the system's
// screen keyboard kept closed, a real keyboard's typing. No game data.

#include "test_framework.h"

#include "gt4r/app/achievement_rows.h"
#include "gt4r/app/text_field.h"

#include <SDL3/SDL_hints.h>

#include <string>
#include <vector>

using gt4r::TextField;
using Action = gt3r::PointerInput::Action;
using Result = TextField::Result;

namespace {
// A page drawn in memory, for where the keyboard's keys are.
struct Page {
    SDL_Surface* surface = SDL_CreateSurface(640, 360, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer* renderer = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    ~Page() {
        if (renderer) SDL_DestroyRenderer(renderer);
        if (surface) SDL_DestroySurface(surface);
    }
};

// The first key from the top left, as drawn: the 1 of either layout.
bool first_key(const TextField& f, float& x, float& y) {
    for (y = 0; y < 360; y += 2)
        for (x = 0; x < 640; x += 2)
            if (f.keyboard().clickable(x, y)) return true;
    return false;
}
// The last one: the finishing key.
bool last_key(const TextField& f, float& x, float& y) {
    for (y = 358; y >= 0; y -= 2)
        for (x = 638; x >= 0; x -= 2)
            if (f.keyboard().clickable(x, y)) return true;
    return false;
}
} // namespace

TEST(text_field_types_by_taps) {
    Page page;
    CHECK(page.renderer != nullptr);
    if (!page.renderer) return;
    gt3r::Ui ui(page.renderer);
    const gt3r::MenuInput none;
    for (const TextField::Layout layout : {TextField::Layout::Text, TextField::Layout::Number}) {
        TextField f;
        f.open("Title", "Done", "20", false, layout, true);
        CHECK(f.active() && f.keyboard_open());
        CHECK(f.update(nullptr, none, {}) == Result::None); // (the press that opened it)
        f.draw(ui);
        float x = 0, y = 0;
        CHECK(first_key(f, x, y));
        CHECK(f.update(nullptr, none, {{Action::Kind::Click, x, y}}) == Result::None);
        CHECK(f.update(nullptr, none, {{Action::Kind::Click, x, y}}) == Result::None);
        CHECK(f.text == "2011");
        CHECK(last_key(f, x, y));
        CHECK(f.update(nullptr, none, {{Action::Kind::Click, x, y}}) == Result::Done);
        CHECK(!f.active() && !f.keyboard_open());
    }
}

TEST(text_field_back_cancels) {
    TextField f;
    const gt3r::MenuInput none;
    f.open("Title", "Done", "", false, TextField::Layout::Text, true);
    f.update(nullptr, none, {});
    CHECK(f.update(nullptr, none, {{Action::Kind::Back, 10, 10}}) == Result::Cancel);
    CHECK(!f.active());
}

TEST(text_field_real_keyboard_closes_the_games) {
    TextField f;
    const gt3r::MenuInput none;
    f.open("Title", "Done", "My ", false, TextField::Layout::Text, true);
    f.update(nullptr, none, {});
    SDL_Event e{};
    e.type = SDL_EVENT_TEXT_INPUT, e.text.text = "race";
    f.event(e);
    CHECK(f.active() && !f.keyboard_open());
    CHECK(f.text == "My race");
    e = {};
    e.type = SDL_EVENT_KEY_DOWN, e.key.key = SDLK_RETURN;
    f.event(e);
    CHECK(f.update(nullptr, none, {}) == Result::Done);
    CHECK(!f.active());
}

TEST(text_field_keeps_the_systems_keyboard_closed) {
    const bool video = SDL_WasInit(SDL_INIT_VIDEO) != 0;
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!video && !SDL_InitSubSystem(SDL_INIT_VIDEO)) SKIP("no video");
    SDL_Window* window = SDL_CreateWindow("", 64, 64, SDL_WINDOW_HIDDEN);
    CHECK(window != nullptr);
    if (window) {
        SDL_ResetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD);
        TextField f;
        const gt3r::MenuInput none;
        f.open("Title", "Done", "", false, TextField::Layout::Text, true);
        f.update(window, none, {});
        CHECK(SDL_TextInputActive(window));
        CHECK(!SDL_GetHintBoolean(SDL_HINT_ENABLE_SCREEN_KEYBOARD, true));
        f.update(window, none, {{Action::Kind::Back, 0, 0}});
        CHECK(!SDL_TextInputActive(window));
        SDL_DestroyWindow(window);
    }
    if (!video) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
}

TEST(text_field_hides_a_password) {
    TextField f;
    f.open("Password", "Done", "", false, TextField::Layout::Password, false);
    SDL_Event e{};
    e.type = SDL_EVENT_TEXT_INPUT, e.text.text = "a!B9";
    f.event(e);
    CHECK(f.text == "a!B9" && f.shown() == "****");
    f.cancel();
    CHECK(!f.active());
    f.open("Username", "Done", "Racer", false, TextField::Layout::Text, false);
    CHECK(f.shown() == "Racer");
}

TEST(achievement_rows_tabs_and_states) {
    namespace rows = gt4r::achievement_rows;
    const auto one = [](const char* title, unsigned points, bool unlocked, const char* progress = "") {
        gt3r::ra::Achievement a{};
        a.title = title, a.points = points, a.unlocked = unlocked, a.progress = progress, a.description = std::string("How: ") + title;
        return a;
    };
    std::vector<gt3r::ra::Achievement> list = {one("First", 5, true), one("Second", 1, false), one("Third", 10, false, "3/10"), one("Fourth", 1, true)};
    list[3].pending = true;
    CHECK(rows::summary(list) == "2 of 4 unlocked   6 points");
    CHECK(rows::tabs(list) == std::vector<std::string>({"All (4)", "Locked (2)", "Unlocked (2)", "Account"}));
    gt4r::PageRows page;
    rows::add(page, list, rows::kAll, true);
    CHECK(page.rows.size() == 4 && page.rows[0].value == "Unlocked   5 pts" && page.rows[1].value == "Locked   1 pt");
    CHECK(page.rows[2].value == "3/10   10 pts" && page.rows[3].value == "Pending sync   1 pt" && page.rows[2].help == "How: Third");
    page.rows.clear();
    rows::add(page, list, rows::kLocked, false);
    CHECK(page.rows.size() == 2 && page.rows[0].label == "Second");
    page.rows.clear();
    rows::add(page, list, rows::kUnlocked, false);
    CHECK(page.rows.size() == 2 && page.rows[1].value == "Unlocked   1 pt");
}

// The signs' key: every one of them can be typed without a real keyboard, in any text field.
TEST(text_field_types_symbols) {
    Page page;
    CHECK(page.renderer != nullptr);
    if (!page.renderer) return;
    gt3r::Ui ui(page.renderer);
    for (const TextField::Layout layout : {TextField::Layout::Text, TextField::Layout::Password}) {
        TextField f;
        f.open("Title", "Done", "", false, layout, true);
        const gt3r::MenuInput none;
        CHECK(f.update(nullptr, none, {}) == Result::None);
        f.draw(ui);
        float x = 0, y = 0;
        CHECK(first_key(f, x, y));
        // Each place of the keyboard pressed in turn until the first key types its sign: that place is the signs' key.
        bool found = false;
        for (float ky = 200; ky < 360 && !found; ky += 6)
            for (float kx = 100; kx < 540 && !found; kx += 12) {
                TextField g;
                g.open("Title", "Done", "", false, layout, true);
                (void)g.update(nullptr, none, {});
                g.draw(ui);
                if (!g.keyboard().clickable(kx, ky) || g.update(nullptr, none, {{Action::Kind::Click, kx, ky}}) != Result::None) continue;
                g.text.clear();
                (void)g.update(nullptr, none, {{Action::Kind::Click, x, y}});
                found = g.text == "!";
            }
        CHECK(found);
    }
}
