// RetroAchievements: signing in, the disc's achievements and the account. On the game's own page (app/rspec_face.h) as the rest of
// the R-Spec Menu; the shared engine's page where that is not to be had (another disc than Spec II).

#include "gt4r/app/app.h"

#include "app/achievements_ui.h"
#include "gt4r/app/achievement_rows.h"
#include "gt4r/app/page.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/app/text_field.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace gt4r {
namespace {

namespace list = achievement_rows;

void wipe(std::string& s) {
    std::fill(s.begin(), s.end(), '\0');
    s.clear();
}

class AchievementsScreen final : public Screen {
public:
    ~AchievementsScreen() override { field_.cancel(), wipe(password_), wipe(field_.text); }

    bool landscape_ui() const override { return !NativePage::on(); }
    bool follows_aspect() const override { return NativePage::on(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }
    bool menu_input_any_device() const override { return true; }
    void cancel_contact() override { page_.cancel(); }

    void on_event(App&, const SDL_Event& e) override {
        if (!NativePage::on()) return page_.event(e);
        if (!field_.active()) return;
        // (a name or a password is often pasted)
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_V && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
            if (char* clip = SDL_GetClipboardText()) {
                SDL_Event paste{};
                paste.type = SDL_EVENT_TEXT_INPUT, paste.text.text = clip;
                field_.event(paste);
                SDL_free(clip);
            }
            return;
        }
        field_.event(e);
    }

    void update(App& app, double dt) override {
        if (NativePage::ready(app)) {
            const bool back = native(app, dt);
            if (back) return app.pop();
            if (NativePage::on()) return;
            field_.cancel(), wipe(field_.text); // (the engine's page from here)
        }
        if (page_.update(app.achievements, app.window(), app.menu(), app.pointer(), dt, app.touch_ui())) app.pop();
    }

    void render(App& app, Ui& ui) override {
        if (!NativePage::on()) return page_.render(app.achievements, ui);
        native_.render(app, ui);
        if (field_.keyboard_open()) field_.draw(ui);
        else if (question_.open()) question_.render(ui);
    }

private:
    enum Field { kName, kPassword };

    // True: back.
    bool native(App& app, double dt) {
        gt3r::ra::Client& client = app.achievements;
        refresh(app);
        const bool typing = field_.active();
        if (typing) typed(app);
        const bool asked = question_.open();
        if (asked) question_.update(app, dt);

        const bool account = sample_ || !client.account().empty(), busy = client.busy(), syncing = client.sync_pending();
        NativePage::Look l;
        l.title = "RetroAchievements", l.window = sample_ ? "Sample" : client.status(), l.message = error_, l.bad = true;
        rows_.rows.clear();
        if (!account) {
            l.place = "achievements-sign-in", l.side = "Casual Mode";
            sign_in_rows(app, client, busy);
        } else if (active_) {
            l.place = "achievements", l.side = list::summary(items_), l.tabs = list::tabs(items_), l.tab = tab_;
            if (syncing) l.window = "Some unlocks are waiting to sync. Keep the game open.";
            if (tab_ == list::kAccount) account_rows(client, busy);
            else list::add(rows_, items_, tab_, syncing);
            l.empty = tab_ == list::kLocked ? "Every achievement is unlocked." : tab_ == list::kUnlocked ? "No achievement is unlocked yet." : "This disc has no achievements.";
        } else {
            l.place = "achievements-account", l.side = "Casual Mode";
            account_rows(client, busy);
        }
        if (field_.active() && !field_.keyboard_open()) l.typing = field_is_ == kName ? "Username" : "Password", l.typed = field_.shown();
        const NativePage::Did did = native_.update(app, dt, l, rows_, !typing && !asked);
        rows_.rows.clear(); // (they hold this turn's places)
        if (did.tab >= 0 && did.tab < list::kTabs && did.tab != tab_) tab_ = did.tab, rows_.selected = 0;
        return did.back;
    }

    void sign_in_rows(App& app, gt3r::ra::Client& client, bool busy) {
        const auto field = [&](const char* name, Field which, std::string value) {
            PageRow& r = rows_.action(name, std::move(value), "type", [this, &app, which, name] {
                error_.clear(), field_is_ = which;
                field_.open(app, name, "Done", which == kName ? username_ : std::string(), false, which == kName ? TextField::Layout::Text : TextField::Layout::Password);
            });
            r.enabled = !busy;
            r.help = which == kName ? "Your name on retroachievements.org." : "Your password on retroachievements.org. It is never saved.";
        };
        field("Username", kName, username_);
        field("Password", kPassword, std::string(password_.size(), '*'));
        PageRow& remember = rows_.choice("Remember me", {"No", "Yes"}, remember_, [this](size_t i) { remember_ = i == 1; });
        remember.enabled = !busy, remember.help = "Yes saves a login token on this device, so that you are signed in the next time.";
        PageRow& go = rows_.action("Sign in", busy ? "Please wait" : "", "sign in", [this, &client] {
            if (username_.empty() || password_.empty()) return void(error_ = "Enter your username and password.");
            error_.clear();
            client.sign_in(username_, password_, remember_);
            wipe(password_);
        });
        go.enabled = !busy, go.help = "Signing in shares game activity and unlocks with RetroAchievements.";
        rows_.heading("");
        rows_.info("Signing in shares game activity and unlocks with RetroAchievements.", "");
        rows_.info("Your password is never saved.", "");
    }

    void account_rows(gt3r::ra::Client& client, bool busy) {
        const bool signed_in = client.signed_in(), syncing = client.sync_pending();
        rows_.info(signed_in ? "Signed in as" : "Account", client.account());
        rows_.info("Mode", "Casual").help = "Achievements are earned in casual mode. They are off in campaigns of your own.";
        if (!active_) {
            PageRow& r = rows_.action(signed_in ? "Try again" : "Try to sign in again", syncing ? "Waiting for sync" : "", "try again", [&client] {
                if (!client.sync_pending()) client.retry();
            });
            r.enabled = !busy && !syncing, r.help = client.status();
        }
        PageRow& out = rows_.action(signed_in ? "Sign out" : "Forget saved login", "", "sign out", [this, &client] {
            question_.ask("Sign out?",
                          {client.sync_pending() ? std::string("Unsynced unlocks may be lost. Sign out anyway?") : "Remove the saved login for " + client.account() + " from this device?"},
                          "Sign out", "Cancel", [this, &client] { client.sign_out(), tab_ = list::kAll, rows_.selected = 0; });
        });
        out.enabled = !busy, out.help = "Removes the saved login from this device.";
    }

    // The name or the password being typed.
    void typed(App& app) {
        const TextField::Result r = field_.update(app);
        if (r == TextField::Result::None) return;
        if (r == TextField::Result::Done) {
            std::string& to = field_is_ == kName ? username_ : password_;
            wipe(to), to = field_.text;
            rows_.selected = field_is_ == kName ? 1 : 3; // (the next one to fill in)
        }
        wipe(field_.text);
    }

    // The list as the client has it: looked at as the set comes or goes, and as the unlocks reach the server.
    void refresh(App& app) {
        const gt3r::ra::Client& client = app.achievements;
        if (app.scripted() && std::getenv("GT4R_ACHIEVEMENTS_SAMPLE")) { // (pictures of the page: a scripted run signs in to nothing)
            if (!sample_) items_ = sample();
            sample_ = active_ = true;
            return;
        }
        if (client.active() == active_ && client.sync_pending() == syncing_) return;
        if (client.active() != active_) tab_ = list::kAll, rows_.selected = 0;
        active_ = client.active(), syncing_ = client.sync_pending();
        items_ = client.list();
    }
    static std::vector<gt3r::ra::Achievement> sample() {
        std::vector<gt3r::ra::Achievement> out;
        for (gt3r::u32 i = 0; i < 24; ++i) {
            gt3r::ra::Achievement a{};
            a.id = i + 1, a.points = i % 5 ? 5 * (i % 5) : 1, a.unlocked = i % 4 == 0;
            a.title = "Achievement " + std::to_string(i + 1);
            a.description = i % 3 ? "Win a race." : "Win every race of a championship without using nitrous, in a car bought used, with driving aids switched off.";
            if (i % 4 == 2) a.progress = "3/10";
            a.challenge = i == 3, a.unsupported = i == 5;
            out.push_back(std::move(a));
        }
        return out;
    }

    gt3r::ra::Page page_;
    NativePage native_;
    PageRows rows_;
    PageQuestion question_;
    TextField field_;
    Field field_is_ = kName;
    std::string username_, password_, error_;
    std::vector<gt3r::ra::Achievement> items_;
    int tab_ = list::kAll;
    bool remember_ = false, active_ = false, syncing_ = false, sample_ = false;
};

} // namespace

std::unique_ptr<Screen> make_achievements_screen() { return std::make_unique<AchievementsScreen>(); }

} // namespace gt4r
