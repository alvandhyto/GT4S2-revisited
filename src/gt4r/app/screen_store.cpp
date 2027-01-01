// The mod store's page (docs/specs/mod-store.md): the site's mods as cards on the game's own page (the R-Spec Menu's project,
// menu/rspec_page.h, its page "store"), what is installed and a mod's own page as rows. On a disc without those pages the cards are
// rows too.

#include "gt4r/app/app.h"
#include "gt4r/app/game_area.h"
#include "gt4r/app/mod_store.h"
#include "gt4r/app/page.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/app/star_row.h"
#include "gt4r/app/text_field.h"
#include "gt4r/app/updates.h"
#include "gt4r/menu/rspec_page.h"

#include "base/config.h"
#include "base/log.h"
#include "vfs/mod_archive.h"
#include "vfs/vfs.h"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <map>

namespace gt4r {

namespace {

namespace rspec = menu::rspec;
using store::Mod;
using store::PictureKey;
using Pointer = gt3r::PointerInput::Action;
using Stage = store::Job::Stage;

constexpr int kColumns = 3, kLines = 3, kCards = kColumns * kLines; // (projects/rspec has them too)
constexpr int kInstalledTab = store::kTypes;
constexpr u64 kLarge = 300'000'000; // asked about before it is downloaded
constexpr const char* kDisclaimer = "Mods are made by players and are not tested by GT4 R-Spec.";
constexpr const char* kOwnChanges = "If you changed something in its folder yourself, that is lost.";

std::string date_text(const std::string& d) { // "2026-12-20" as "20 Dec 2026"
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (d.size() != 10) return d;
    const int month = std::atoi(d.c_str() + 5), day = std::atoi(d.c_str() + 8);
    return month < 1 || month > 12 ? d : std::to_string(day) + " " + kMonths[month - 1] + " " + d.substr(0, 4);
}

// The pictures as textures: those drawn last are kept.
class PictureWall {
public:
    ~PictureWall() {
        for (auto& [key, t] : kept_) SDL_DestroyTexture(t.texture);
    }
    enum class Fit { Cover, Inside };
    // Draws it in `at`; false: it is not here (yet, or at all: `missing`).
    bool draw(App& app, const PictureKey& key, const gt3r::UiRect& at, Fit fit, bool* missing = nullptr) {
        if (missing) *missing = false;
        auto it = kept_.find(key);
        if (it == kept_.end()) {
            store::Picture p;
            const store::Store::PictureState s = mod_store().store(app).picture(key, p);
            if (missing) *missing = s == store::Store::PictureState::Missing;
            if (s != store::Store::PictureState::Ready) return false;
            SDL_Texture* t = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, p.width, p.height);
            if (!t) return false;
            SDL_UpdateTexture(t, nullptr, p.rgba.data(), p.width * 4);
            SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
            trim(key.number ? 4 : 90, key.number != 0);
            it = kept_.emplace(key, Kept{t, float(p.width), float(p.height), 0}).first;
        }
        Kept& k = it->second;
        k.used = ++clock_;
        const float wide = k.w / k.h, place = at.w / at.h;
        if (fit == Fit::Cover) {
            SDL_FRect from{0, 0, k.w, k.h};
            if (wide > place) from.w = k.h * place, from.x = (k.w - from.w) / 2;
            else from.h = k.w / place, from.y = (k.h - from.h) / 2;
            const SDL_FRect to{at.x, at.y, at.w, at.h};
            SDL_RenderTexture(app.renderer(), k.texture, &from, &to);
        } else {
            SDL_FRect to{at.x, at.y, at.w, at.h};
            if (wide > place) to.h = at.w / wide, to.y += (at.h - to.h) / 2;
            else to.w = at.h * wide, to.x += (at.w - to.w) / 2;
            SDL_RenderTexture(app.renderer(), k.texture, nullptr, &to);
        }
        return true;
    }

private:
    struct Kept {
        SDL_Texture* texture;
        float w, h;
        u64 used;
    };
    void trim(size_t most, bool large) {
        for (;;) {
            size_t count = 0;
            auto oldest = kept_.end();
            for (auto it = kept_.begin(); it != kept_.end(); ++it)
                if ((it->first.number != 0) == large && (++count, oldest == kept_.end() || it->second.used < oldest->second.used)) oldest = it;
            if (count < most) return;
            SDL_DestroyTexture(oldest->second.texture);
            kept_.erase(oldest);
        }
    }
    std::map<PictureKey, Kept> kept_;
    u64 clock_ = 0;
};

class StoreScreen : public Screen {
public:
    explicit StoreScreen(App& app) {
        const std::string sort = app.config().get("store", "sort").value_or("");
        for (int i = 0; i < store::kSorts; ++i)
            if (sort == store::sort_name(store::Sort(i))) sort_ = store::Sort(i);
        shop(app).open_saved(false);
        if (mod_store().updates(app)) tab_ = kInstalledTab; // (the notice led here)
    }

    bool menu_input_any_device() const override { return true; }
    bool follows_aspect() const override { return NativePage::on(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }
    void on_event(App&, const SDL_Event& e) override {
        if (field_.active()) field_.event(e);
    }

    void update(App& app, double dt) override {
        mod_store().may_install();
        store::Store& s = shop(app);
        if (!asked_site_ && !s.loading()) {
            asked_site_ = true;
            if (!s.fresh()) s.refresh(); // (the list kept shows meanwhile)
        }
        NativePage::ready(app);
        follow_jobs(app), follow_vote(app);
        if (serial_ != s.list_serial()) serial_ = s.list_serial(), pick(app, true);
        if (cut_ > 0) --cut_;
        rested_ += dt;
        if (field_.active()) {
            const TextField::Result r = field_.update(app);
            if (r == TextField::Result::Done) search(app, field_.text);
            return show(app, dt, false);
        }
        if (question_.open()) {
            question_.update(app, dt);
            return show(app, dt, false);
        }
        if (rate_.open()) {
            rate_.update(app);
            return show(app, dt, false);
        }
        if (viewer_) return view(app);
        show(app, dt, true);
    }

    void render(App& app, Ui& ui) override {
        if (viewer_) return draw_viewer(app, ui);
        cards_at_ = {};
        if (NativePage::on()) native_.render(app, ui);
        else own_render(app, ui);
        if (field_.keyboard_open()) field_.draw(ui);
        if (rate_.open()) rate_.render(ui, stars_);
        if (question_.open()) question_.render(ui);
    }

private:
    static store::Store& shop(App& app) { return mod_store().store(app); }

    // ---- what is shown

    bool grid() const { return slug_.empty() && tab_ != kInstalledTab; }
    const Mod* at_cursor(App& app) const {
        const std::vector<Mod>& mods = shop(app).mods();
        return cursor_ >= 0 && cursor_ < int(chosen_.size()) && size_t(chosen_[size_t(cursor_)]) < mods.size() ? &mods[size_t(chosen_[size_t(cursor_)])] : nullptr;
    }
    // The mods of the tab or the search, the cursor on the mod it was on when `stay`.
    void pick(App& app, bool stay) {
        const std::string was = stay ? cursor_slug_ : std::string();
        const std::vector<Mod>& mods = shop(app).mods();
        chosen_ = store::choose(mods, store::Type(std::min(tab_, store::kTypes - 1)), sort_, search_);
        cursor_ = chosen_.empty() ? -1 : 0;
        for (size_t i = 0; i < chosen_.size(); ++i)
            if (!was.empty() && mods[size_t(chosen_[i])].slug == was) cursor_ = int(i);
        first_ = stay ? first_ : 0;
        settle(app);
    }
    int lines() const { return (int(chosen_.size()) + kColumns - 1) / kColumns; }
    // The cursor in view, told to the page.
    void settle(App& app) {
        first_ = std::clamp(first_, 0, std::max(0, lines() - kLines));
        if (cursor_ >= 0) first_ = std::clamp(first_, cursor_ / kColumns - kLines + 1, cursor_ / kColumns);
        const Mod* m = at_cursor(app);
        if (const std::string now = m ? m->slug : std::string(); now != cursor_slug_) cursor_slug_ = now, rested_ = 0;
        ++moved_;
    }
    void move(App& app, int by) {
        const int count = int(chosen_.size());
        if (!count) return;
        int to = cursor_ + by;
        if (std::abs(by) >= kCards) {
            first_ += by / kColumns;
            to = std::clamp(to, cursor_ % kColumns, count - 1);
        } else if (to >= count) {
            if (cursor_ / kColumns == (count - 1) / kColumns) return;
            to = count - 1;
        }
        if (to < 0 || to == cursor_) return;
        cursor_ = to, settle(app);
    }
    // The wheel or a finger: the cards move, the cursor stays in view.
    void roll(App& app, int by) {
        const int to = std::clamp(first_ + by, 0, std::max(0, lines() - kLines));
        if (to == first_) return;
        first_ = to;
        while (cursor_ / kColumns < first_) cursor_ += kColumns;
        while (cursor_ / kColumns >= first_ + kLines) cursor_ -= kColumns;
        cursor_ = std::clamp(cursor_, 0, int(chosen_.size()) - 1);
        settle(app);
    }

    void turn(App& app, int tab) {
        slug_.clear(), message_.clear(), search_.clear();
        tab_ = tab, cut_ = 6, rows_.selected = 0, rows_.scroll.first = 0;
        pick(app, false);
    }
    void next_sort(App& app) {
        int to = (int(sort_) + 1) % store::kSorts;
        if (store::Sort(to) == store::Sort::Rated && !shop(app).rates()) to = (to + 1) % store::kSorts;
        set_sort(app, store::Sort(to));
    }
    void set_sort(App& app, store::Sort s) {
        sort_ = s;
        app.config().set("store", "sort", store::sort_name(s));
        app.save_config();
        pick(app, false);
    }
    void ask_search(App& app) { field_.open(app, "Look for a mod", "Search", search_); }
    void search(App& app, const std::string& text) {
        search_ = text;
        while (!search_.empty() && search_.back() == ' ') search_.pop_back();
        pick(app, false);
    }
    void open_mod(const std::string& slug) {
        back_row_ = rows_.selected, back_first_ = rows_.scroll.first;
        slug_ = slug, picture_ = 1, message_.clear(), rows_.selected = 0, rows_.scroll.first = 0;
    }
    void back(App& app) {
        if (!slug_.empty()) {
            slug_.clear(), message_.clear();
            rows_.selected = back_row_, rows_.scroll.first = back_first_;
            return;
        }
        if (grid() && !search_.empty()) return search(app, "");
        app.pop();
    }
    void say(std::string text, bool bad = false) { message_ = std::move(text), bad_ = bad; }

    // ---- ratings

    // The mod's average as stars in a strip at the foot of its picture; nothing from a site without ratings.
    void rating_strip(Ui& ui, const Mod& m, const gt3r::UiRect& at, bool words) {
        if (m.votes < 0) return;
        const float size = words ? 11.0f : 8.5f, h = size + 3, y = at.y + at.h - h;
        ui.fill(at.x, y, at.w, h, Color{0, 0, 0, 170});
        if (!m.votes) return ui.text(at.x + 3, y + (h - 8) / 2, "Not rated yet", Color{170, 170, 176});
        stars_.draw(ui, at.x + 3, y + 1.5f, size, m.rating);
        const float x = at.x + 3 + StarRow::width(size) + 4;
        ui.text(x, y + (h - 8) / 2, words ? store::stars_text(m.rating) + "   " + store::votes_text(m.votes) : Ui::clip("(" + store::count_text(m.votes) + ")", at.x + at.w - x), Color{225, 225, 230});
    }
    static std::string rating_text(const Mod& m) { return !m.votes ? "Not rated yet" : store::stars_text(m.rating) + " of 5 stars, " + store::votes_text(m.votes); }
    void rate_row(App& app, const Mod& m) {
        const store::Store::Vote v = shop(app).vote(m.slug);
        rows_.info("Rating", rating_text(m));
        if (v.sending) return void(rows_.info("Your rating", "sending..."));
        rows_.action("Your rating", v.stars ? std::to_string(v.stars) + (v.stars == 1 ? " star" : " stars") : "none yet", v.stars ? "change it" : "rate it", [this, a = &app, m, now = v.stars] {
            rate_.ask(m.name, now, [this, a, m](int stars) { message_.clear(), voted_ = m.slug, shop(*a).rate(m, stars); });
        }).help = "Give this mod 1 to 5 stars. gtmods.site counts one rating from this copy of the game; it is not told who you are.";
    }
    void follow_vote(App& app) {
        if (voted_.empty()) return;
        const store::Store::Vote v = shop(app).vote(voted_);
        if (v.sending) return;
        voted_.clear();
        if (v.sent) say(v.stars ? "Your rating is saved. Thank you!" : "Your rating is removed.");
        else say("Not rated: " + v.error, true);
    }

    // ---- installing

    void follow_jobs(App& app) {
        store::Store& s = shop(app);
        std::vector<std::string> told;
        for (const store::Job& j : s.jobs()) {
            if (j.stage == Stage::Asking && !question_.open() && !field_.active()) {
                std::vector<std::string> lines = {"This is in your mods folder already, and it did not come from this mod's page:"};
                for (size_t i = 0; i < j.replaces.size() && i < 5; ++i) lines.push_back(j.replaces[i]);
                PageQuestion::Question q;
                q.title = "Replace what is installed?", q.lines = std::move(lines), q.yes = "Replace", q.no = "Keep";
                q.on_yes = [&s, slug = j.mod.slug] { s.answer(slug, true); };
                q.on_no = [&s, slug = j.mod.slug] { s.answer(slug, false); };
                question_.ask(std::move(q));
            }
            Stage& before = stages_.try_emplace(j.mod.slug, Stage::Waiting).first->second;
            if (before == j.stage) continue;
            before = j.stage;
            if (j.stage == Stage::Installed) say("Installed: " + j.mod.name + " " + j.mod.version);
            else if (j.stage == Stage::Failed) say(j.mod.name + ": " + j.error, true);
            else if (j.stage == Stage::Cancelled) say("Not installed: " + j.mod.name);
            if (j.ended() && j.stage != Stage::Failed) told.push_back(j.mod.slug);
        }
        for (const std::string& slug : told) s.forget(slug), stages_.erase(slug); // (a failure stays on the mod's card)
    }
    void install(App& app, const Mod& mod) {
        const auto start = [this, &app, mod] {
            const store::Installed* in = mod_store().installed(app, mod.slug);
            stages_.erase(mod.slug), message_.clear();
            shop(app).install(mod, in ? in->folders : std::vector<std::string>{});
        };
        // A copy installed by hand, not known to be the site's own file: what the player changed in it would be lost.
        if (const store::Installed* in = mod_store().installed(app, mod.slug); in && in->by_hand)
            return question_.ask("Replace your " + in->name + "?", {"You installed it by hand. The site's version " + mod.version + " (" + store::size_text(mod.size) + ") takes its place.", kOwnChanges},
                                 "Replace", "Keep mine", start);
        if (mod.size < kLarge) return start();
        question_.ask("Download " + store::size_text(mod.size) + "?", {mod.name, "It needs about " + store::size_text(mod.size * 2) + " of free space while it is installed. You can leave the store meanwhile."},
                      "Download", "Cancel", start);
    }
    void remove(App& app, const store::Installed& in) {
        question_.ask("Remove " + in.name + "?", {in.folders.size() == 1 ? "Its folder and everything in it is deleted." : "Its " + std::to_string(in.folders.size()) + " folders and everything in them are deleted."},
                      "Remove", "Keep", [this, &app, folders = in.folders, slug = in.record ? in.record->slug : std::string()] {
                          std::string error, failed;
                          app.course_ahead().forget(); // (it may be reading the mod's files)
                          for (const std::string& id : folders)
                              if (!gt3r::remove_mod_folder(app.mods_dir(), id, &error)) failed = error;
                          if (failed.empty()) say("Removed.");
                          else say(failed, true);
                          shop(app).forget(slug);
                          app.rescan_mods();
                      });
    }
    // What Square does with a mod, and what it is called.
    enum class Act { None, Install, Update, Cancel };
    Act act_of(App& app, const Mod& mod) {
        if (const store::Job* j = shop(app).job(mod.slug); j && !j->ended()) return Act::Cancel;
        const store::Installed* in = mod_store().installed(app, mod.slug);
        if (!in) return Act::Install;
        return mod_store().update(app, *in) ? Act::Update : Act::None;
    }
    static const char* act_name(Act a) { return a == Act::Install ? "install" : a == Act::Update ? "update" : a == Act::Cancel ? "cancel" : ""; }
    void do_act(App& app, const Mod& mod) {
        const Act a = act_of(app, mod);
        if (a == Act::Cancel) shop(app).cancel(mod.slug);
        else if (a != Act::None) install(app, mod);
    }
    static std::string job_text(const store::Job& j, bool brief) {
        const u64 total = j.total();
        const std::string part = total ? std::to_string(std::min<u64>(100, j.done() * 100 / total)) + "%" : "";
        switch (j.stage) {
        case Stage::Waiting: return brief ? "Waiting" : "Waiting for the one before it";
        case Stage::Downloading: return brief ? part : "Downloading  " + part + "  of " + store::size_text(total);
        case Stage::Checking: return brief ? "Checking" : "Checking the download";
        case Stage::Asking:
        case Stage::Ready: return brief ? "Ready" : "Downloaded";
        case Stage::Unpacking: return brief ? "Installing" : "Installing  " + part;
        case Stage::Failed: return brief ? "Failed" : j.error;
        default: return {};
        }
    }
    // A mod's state in a word: a card's badge.
    std::string badge(App& app, const Mod& mod, bool* bad = nullptr) {
        if (bad) *bad = false;
        if (const store::Job* j = shop(app).job(mod.slug); j && (!j->ended() || j->stage == Stage::Failed)) {
            if (bad) *bad = j->stage == Stage::Failed;
            return job_text(*j, true);
        }
        const store::Installed* in = mod_store().installed(app, mod.slug);
        return !in ? "" : mod_store().update(app, *in) ? "Update" : "Installed";
    }

    // ---- the cards on the game's page

    std::vector<std::string> tab_names(App& app) {
        std::vector<std::string> out;
        for (int i = 0; i < store::kTypes; ++i) out.push_back(store::type_name(store::Type(i)));
        const int n = mod_store().updates(app);
        out.push_back(n ? "Installed (" + std::to_string(n) + " new)" : "Installed");
        return out;
    }
    bool failed_job(App& app, const Mod& m) {
        const store::Job* j = shop(app).job(m.slug);
        return j && j->stage == Stage::Failed;
    }
    std::string side_text(App& app) {
        store::Store& s = shop(app);
        for (const store::Job& j : s.jobs())
            if (!j.ended() && j.stage != Stage::Waiting) return Ui::elide(j.mod.name, 110) + ": " + job_text(j, true);
        if (s.loading()) return "Looking at gtmods.site...";
        if (!s.list_error().empty() && s.list() == store::Store::List::Ready) return "Offline: the list from before";
        if (s.list() != store::Store::List::Ready) return "";
        return store::count_text(int(s.mods().size())) + " mods on gtmods.site";
    }
    std::string window_text() const {
        if (!search_.empty()) return "\"" + search_ + "\"   " + store::count_text(int(chosen_.size())) + (chosen_.size() == 1 ? " mod" : " mods");
        const std::string name = store::Type(tab_) == store::Type::Rebadged ? "GT4 Rebadged: PCSX2 texture packs" : store::type_name(store::Type(tab_));
        return name + "   " + store::count_text(int(chosen_.size()));
    }
    // What stands in the place of the cards when there are none.
    std::pair<std::string, std::string> empty_text(App& app) {
        store::Store& s = shop(app);
        if (!chosen_.empty()) return {};
        if (s.list() == store::Store::List::Failed) return {"The store cannot be opened", s.list_error()};
        if (s.list() != store::Store::List::Ready) return {"Looking at gtmods.site...", ""};
        return !search_.empty() ? std::pair<std::string, std::string>{"No mod has that in its name", ""} : std::pair<std::string, std::string>{"No mods of this kind yet", ""};
    }
    bool failed(App& app) const { return shop(app).list() == store::Store::List::Failed; }

    void native_grid(App& app, double dt, bool keys) {
        store::Store& s = shop(app);
        menu::LobbyView v;
        v.text["page"] = "store", v.text["place"] = "store";
        v.text["title"] = "Mod Store", v.text["side"] = side_text(app), v.text["window"] = window_text(), v.text["back"] = "Back";
        v.text["sort"] = store::sort_name(sort_), v.text["sort_tip"] = "The order of the mods. Press for the next: newest, highest rated, most popular, name, oldest, largest.";
        v.text["find"] = failed(app) ? "Try again" : search_.empty() ? "Search..." : "Search:  " + search_;
        v.text["find_tip"] = failed(app) ? "Ask gtmods.site once more." : "Look for a mod by its name, its maker or its author, among all kinds.";
        std::tie(v.text["empty"], v.text["empty2"]) = empty_text(app);
        v.text["message"] = message_, v.number["message_bad"] = bad_;
        if (field_.active()) v.text["typing"] = "Look for a mod, then Enter", v.text["typed"] = field_.text + "_";
        v.number["cut"] = cut_ > 0, v.number["tab"] = tab_;
        v.number["page_serial"] = tab_ * 2 + 1, v.number["focus_serial"] = moved_;
        v.number["cursor"] = cursor_ < 0 ? -1 : cursor_ - first_ * kColumns;
        const int part = lines() <= kLines ? 1000 : std::max(60, 1000 * kLines / lines());
        v.number["bar_part"] = part, v.number["bar_from"] = lines() <= kLines ? 0 : std::max(first_ ? 1 : 0, (1000 - part) * first_ / (lines() - kLines));

        menu::LobbyRows tabs, cards, hints;
        for (const std::string& name : tab_names(app)) tabs.emplace_back().label = name, tabs.back().note = kDisclaimer;
        for (int k = 0; k < kCards && first_ * kColumns + k < int(chosen_.size()); ++k) {
            const Mod& m = s.mods()[size_t(chosen_[size_t(first_ * kColumns + k)])];
            menu::LobbyRow& r = cards.emplace_back();
            r.label = m.name, r.value = (m.author.empty() ? m.make : m.author) + (m.author.empty() && m.make.empty() ? "" : "  ") + store::size_text(m.size);
            r.detail = badge(app, m, &r.warn);
        }
        const Mod* m = at_cursor(app);
        if (m) info(app, *m, v);
        v.text["tip"] = kDisclaimer;
        std::vector<std::string> verbs;
        const auto hint = [&](const std::string& sign, const std::string& what, const char* verb) {
            v.text["sign" + std::to_string(hints.size())] = sign;
            menu::LobbyRow& h = hints.emplace_back();
            h.label = what, h.state = int(Ui::text_width(sign) * 480.0f / float(Ui::kHeight) + 0.5f);
            verbs.push_back(verb);
        };
        if (m) hint("{Cross}", "details", "press");
        if (const Act a = m ? act_of(app, *m) : Act::None; a != Act::None) hint("{Square}", act_name(a), "other");
        hint("{Select}", "sort", "sort"), hint("{Start}", "search", "find");
        if (!app.touch_ui()) hint("{L1} {R1}", "kind", "");
        v.list("tabs", std::move(tabs)), v.list("cards", std::move(cards)), v.list("hints", std::move(hints));

        native_.paint([this](App& a, Ui& ui, const std::string& place, const gt3r::UiRect& at) { paint(a, ui, place, at); });
        const int first = first_;
        for (RspecFace::Act a : native_.update(app, dt, std::move(v), keys)) {
            if (a.list == "hints") {
                if (a.index < 0 || a.index >= int(verbs.size())) continue;
                const std::string verb = verbs[size_t(a.index)];
                a = {verb == "press" || verb == "other" ? "cards" : "", cursor_ - first * kColumns, verb, 0};
            }
            if (a.verb == "back") return back(app);
            if (a.list == "tabs" && a.index >= 0 && a.index <= kInstalledTab) return turn(app, a.index);
            if (a.verb == "sort") return next_sort(app);
            if (a.verb == "find") return failed(app) ? s.refresh() : ask_search(app);
            if (a.verb == "move") move(app, a.arg);
            if (a.list != "cards" || a.index < 0 || first * kColumns + a.index >= int(chosen_.size())) continue;
            cursor_ = first * kColumns + a.index;
            if (a.verb == "focus") {
                settle(app);
                continue;
            }
            const Mod mod = *at_cursor(app);
            if (a.verb == "press") return open_mod(mod.slug);
            if (a.verb == "other") return do_act(app, mod);
        }
        if (!keys) return;
        for (const Pointer& a : app.pointer()) {
            if (a.kind == Pointer::Kind::Wheel && cards_at_.contains(a.x, a.y)) roll(app, a.wheel > 0 ? -1 : 1);
            if (cards_at_.w > 0)
                if (const int by = drag_.feed(a, cards_at_, cards_at_.h / kLines)) roll(app, -by);
        }
    }
    // The mod with the cursor, beside the cards.
    void info(App& app, const Mod& m, menu::LobbyView& v) {
        const store::Store::Page* page = rested_ > 0.35 || m.author.empty() ? peek(app, m) : nullptr;
        const std::string author = !m.author.empty() ? m.author : page && page->ready ? page->details.author : std::string();
        std::vector<std::string> lines;
        if (!author.empty()) lines.push_back("By " + author);
        lines.push_back("Version " + m.version + "   " + store::size_text(m.size));
        lines.push_back(store::count_text(m.downloads) + (m.downloads == 1 ? " download" : " downloads"));
        if (!m.updated.empty()) lines.push_back("Updated " + date_text(m.updated));
        lines.push_back(state_text(app, m));
        v.text["info_name"] = m.name;
        for (size_t i = 0; i < lines.size() && i < 5; ++i) v.text["info_line" + std::to_string(i)] = lines[i];
        if (!page || !page->ready) return;
        const std::vector<std::string> about = wrap(page->details.description, (188 + 0.6f * game_area::menu_side()) * 0.75f * 1.15f);
        for (size_t i = 0; i < about.size() && i < 6; ++i) v.text["info_about" + std::to_string(i)] = about[i] + (i == 5 && about.size() > 6 ? " ..." : "");
    }
    static std::vector<std::string> wrap(const std::string& text, float width) {
        std::vector<std::string> out;
        for (size_t at = 0; at <= text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            const std::string line = text.substr(at, end - at);
            if (line.empty()) out.emplace_back();
            else for (std::string& l : Ui::wrap(line, width)) out.push_back(std::move(l));
            at = end + 1;
        }
        return out;
    }
    std::string state_text(App& app, const Mod& m) {
        if (const store::Job* j = shop(app).job(m.slug); j && (!j->ended() || j->stage == Stage::Failed)) return job_text(*j, false);
        const store::Installed* in = mod_store().installed(app, m.slug);
        if (!in) return {};
        return mod_store().update(app, *in) ? "Installed: " + (in->version.empty() ? "an older version" : in->version) + ", an update is out" : in->unsure ? "Installed, not the site's file" : "Installed";
    }
    // A mod's page, asked for once the cursor rests on it.
    const store::Store::Page* peek(App& app, const Mod& m) { return rested_ > 0.35 ? &shop(app).page(m) : nullptr; }

    // The pictures' places on the game's page.
    void paint(App& app, Ui& ui, const std::string& place, const gt3r::UiRect& at) {
        if (place.rfind("card", 0) == 0) {
            const int k = std::atoi(place.c_str() + 4), i = first_ * kColumns + k;
            if (i < 0 || i >= int(chosen_.size())) return;
            if (k == 0) cards_at_ = {at.x, at.y, at.w * 3.1f, at.h * 92 / 60 * kLines};
            const Mod& m = shop(app).mods()[size_t(chosen_[size_t(i)])];
            bool missing = m.pictures == 0;
            if (missing || !wall_.draw(app, {m.id, 0}, at, PictureWall::Fit::Cover, &missing))
                if (missing) ui.text_center_in(at.x, at.w, at.y + at.h / 2 - 8, "No picture", Color{120, 120, 126});
            rating_strip(ui, m, at, false);
        } else if (place == "preview" || place == "aside") {
            const Mod* m = shown(app);
            if (m) large(app, ui, *m, slug_.empty() ? 1 : picture_, at, !slug_.empty() || rested_ > 0.4), rating_strip(ui, *m, at, true);
        }
    }
    // The mod the window beside the rows or the cards is of.
    const Mod* shown(App& app) {
        if (!slug_.empty()) return mod_here(app) ? &*mod_here_ : nullptr;
        if (tab_ != kInstalledTab) return at_cursor(app);
        return rows_.selected >= 0 && size_t(rows_.selected) < row_slugs_.size() ? shop(app).find(row_slugs_[size_t(rows_.selected)]) : nullptr;
    }
    // One of a mod's pictures, the small one in its place until it is here.
    void large(App& app, Ui& ui, const Mod& m, int number, const gt3r::UiRect& at, bool fetch) {
        ui.fill(at.x, at.y, at.w, at.h, Color{16, 16, 18});
        bool missing = m.pictures == 0;
        if (!missing && fetch && wall_.draw(app, {m.id, number}, at, PictureWall::Fit::Inside, &missing)) return;
        if (m.pictures != 0 && number == 1 && wall_.draw(app, {m.id, 0}, at, PictureWall::Fit::Inside)) return;
        ui.text_center_in(at.x, at.w, at.y + at.h / 2 - 4, missing ? "No picture" : "...", Color{130, 130, 136});
    }

    // ---- the pages of rows: a mod's own, what is installed, and the cards where the game's page cannot be shown

    // The mod whose page is open: as the site has it, or what is known of it when it has not.
    bool mod_here(App& app) {
        if (const Mod* m = shop(app).find(slug_)) return mod_here_ = *m, true;
        mod_here_.reset();
        return false;
    }

    void build(App& app) {
        rows_.rows.clear(), row_slugs_.clear();
        if (!slug_.empty()) mod_rows(app);
        else if (tab_ == kInstalledTab) installed_rows(app);
        else list_rows(app);
        row_slugs_.resize(rows_.rows.size());
    }
    float text_room() const { return NativePage::on() ? (320 + 1.2f * game_area::menu_side()) * 0.75f * 1.08f : 350.0f; }

    void mod_rows(App& app) {
        App* a = &app;
        const store::Installed* in = mod_store().installed(app, slug_);
        const bool here = mod_here(app);
        if (!here && !in) {
            slug_.clear();
            return installed_or_list(app);
        }
        if (!here) {
            rows_.info("Installed", in->version);
            rows_.action("Remove", "", "remove it", [this, a, i = *in] { remove(*a, i); });
            rows_.info(shop(app).loading() ? "Looking at gtmods.site..." : !shop(app).list_error().empty() ? shop(app).list_error() : "This mod is no longer on the site.", "");
            return;
        }
        const Mod m = *mod_here_;
        const store::Store::Page& page = shop(app).page(m);
        const store::Job* j = shop(app).job(slug_);
        const Act act = act_of(app, m);
        if (act == Act::Cancel) {
            rows_.action("Cancel", job_text(*j, false), "cancel", [a, m] { shop(*a).cancel(m.slug); });
        } else {
            if (j && j->stage == Stage::Failed) rows_.info(j->error, "").bad = true;
            if (act == Act::Install) rows_.action(j && j->stage == Stage::Failed ? "Try again" : "Install", store::size_text(m.size), "install it", [this, a, m] { install(*a, m); });
            else if (act == Act::Update) rows_.action("Update", in->version + "  to  " + m.version, "update it", [this, a, m] { install(*a, m); }).help = "The version you have stays until the new one is downloaded and checked.";
            else rows_.info("Installed", in->version);
            if (in && in->unsure && act == Act::None)
                rows_.action("Get the site's version", store::size_text(m.size), "replace yours", [this, a, m] { install(*a, m); }).help =
                    "Your copy is not the same as the site's, and its version does not say which is newer.";
            if (in) rows_.action("Remove", "", "remove it", [this, a, i = *in] { remove(*a, i); });
        }
        if (m.votes >= 0) rate_row(app, m);
        rows_.action("Web page", "gtmods.site", "open it", [this, m] {
            if (!open_web_page(std::string(store::kSite) + "/mods/" + store::kGame + "/" + m.slug)) say("The browser could not be opened.", true);
        }).help = "The mod's page on gtmods.site: everything written about it, and its other versions.";
        const int pictures = page.ready ? page.details.pictures : std::max(m.pictures, 0);
        if (pictures > 0) {
            picture_ = std::clamp(picture_, 1, pictures);
            PageRow& r = rows_.action("Pictures", std::to_string(picture_) + " of " + std::to_string(pictures), "view", [this, pictures] { viewer_ = true, viewer_pictures_ = pictures; });
            if (pictures > 1) r.change = [this, pictures](int by) { picture_ = (picture_ - 1 + by + pictures) % pictures + 1; };
        }
        rows_.heading("About");
        const std::string author = !m.author.empty() ? m.author : page.details.author;
        if (!author.empty()) rows_.info("By", author);
        rows_.info("Version", m.version);
        if (!m.updated.empty()) rows_.info("Updated", date_text(m.updated));
        rows_.info("Downloads", store::count_text(m.downloads));
        rows_.info("Size", store::size_text(m.size));
        if (page.ready && !page.details.license.empty()) rows_.info("License", page.details.license);
        if (!page.ready) {
            if (page.error.empty()) rows_.info("Reading its page...", "");
            else rows_.action("Read its page again", page.error, "try again", [a, m] { shop(*a).page(m, true); }).bad = true;
            return;
        }
        for (const auto& [name, text] : {std::pair<const char*, const std::string*>{"Description", &page.details.description}, {"New in this version", &page.details.changes}}) {
            if (text->empty()) continue;
            rows_.heading(name);
            for (const std::string& line : wrap(*text, text_room())) rows_.info(line, "");
        }
    }
    void installed_or_list(App& app) {
        if (tab_ == kInstalledTab) installed_rows(app);
        else list_rows(app);
    }

    void installed_rows(App& app) {
        App* a = &app;
        store::Store& s = shop(app);
        const std::vector<store::Installed>& in = mod_store().installed(app);
        const auto mark = [this](const std::string& slug) { row_slugs_.resize(rows_.rows.size()), row_slugs_.back() = slug; };
        std::vector<Mod> updates;
        bool by_hand = false;
        for (const store::Installed& i : in)
            if (const Mod* m = mod_store().update(app, i); m && act_of(app, *m) == Act::Update) updates.push_back(*m), by_hand |= i.by_hand;
        if (updates.size() > 1) {
            u64 size = 0;
            for (const Mod& m : updates) size += m.size;
            rows_.action("Update all " + std::to_string(updates.size()), store::size_text(size), "update them", [this, a, updates, size, by_hand] {
                std::vector<std::string> lines{store::size_text(size) + " to download, one after the other.", "Each keeps its old version until the new one is downloaded and checked."};
                if (by_hand) lines.push_back("If you changed something in a mod's folder yourself, that is lost.");
                question_.ask("Update " + std::to_string(updates.size()) + " mods?", std::move(lines),
                              "Update", "Cancel", [this, a, updates] {
                                  message_.clear();
                                  for (const Mod& m : updates) {
                                      const store::Installed* i = mod_store().installed(*a, m.slug);
                                      stages_.erase(m.slug), shop(*a).install(m, i ? i->folders : std::vector<std::string>{});
                                  }
                              });
            });
        }
        rows_.action("Look for updates now", s.loading() ? "looking..." : !s.list_error().empty() ? s.list_error() : "", "look", [a] { shop(*a).refresh(); }).bad = !s.loading() && !s.list_error().empty();
        rows_.choice("Look for updates at the start", {"Off", "On"}, ModStore::checks(app), [a](size_t i) { ModStore::set_checks(*a, i == 1); }).help =
            "When the game starts, whether gtmods.site has newer versions of the store's mods you have. Nothing is downloaded by itself.";
        // What there is to do comes first: updates, then copies that differ from the site's.
        std::vector<const store::Installed*> order;
        for (const store::Installed& i : in) order.push_back(&i);
        const auto rank = [&](const store::Installed* i) { return mod_store().update(app, *i) ? 0 : i->unsure ? 1 : 2; };
        std::stable_sort(order.begin(), order.end(), [&](const auto* a, const auto* b) { return rank(a) < rank(b); });
        for (const bool from_store : {true, false}) {
            bool headed = false;
            for (const store::Installed* mod : order) {
                const store::Installed& i = *mod;
                if (bool(i.record) != from_store) continue;
                if (!std::exchange(headed, true)) rows_.heading(from_store ? "On gtmods.site" : "Not found on gtmods.site");
                const std::string label = i.name + (i.version.empty() ? "" : "  " + i.version);
                if (!from_store) {
                    PageRow& r = rows_.info(label, i.author);
                    r.help = "No mod of the site's is surely this one, so the store cannot look for updates of it.";
                    continue;
                }
                const std::string slug = i.record->slug;
                const Mod* site = s.find(slug);
                const Mod* newer = mod_store().update(app, i);
                const store::Job* j = s.job(slug);
                const bool busy = j && !j->ended();
                PageRow& r = rows_.action(label, busy ? job_text(*j, false) : newer ? "Update: " + newer->version + "  (" + store::size_text(newer->size) + ")" : i.unsure ? "not the site's file" : site ? "up to date" : s.list() == store::Store::List::Ready ? "not on the site now" : "",
                                          "details", [this, slug] { open_mod(slug); });
                if (j && j->stage == Stage::Failed) r.value = "Not updated", r.help = j->error;
                if (busy) r.other = [a, slug] { shop(*a).cancel(slug); }, r.other_hint = "cancel";
                else if (newer) r.other = [this, a, m = *newer] { install(*a, m); }, r.other_hint = "update";
                else r.other = [this, a, i] { remove(*a, i); }, r.other_hint = "remove";
                if (i.unsure && !newer && !busy && r.help.empty()) r.help = "It is on the site, but your copy differs from it, and its version does not say which is newer.";
                mark(slug);
            }
        }
        if (in.empty()) rows_.info("No mods are installed.", "");
    }

    static std::vector<std::string> sort_names() {
        std::vector<std::string> out;
        for (int i = 0; i < store::kSorts; ++i) out.push_back(store::sort_name(store::Sort(i)));
        return out;
    }
    void list_rows(App& app) {
        App* a = &app;
        store::Store& s = shop(app);
        rows_.choice("Order", sort_names(), size_t(sort_),
                     [this, a](size_t i) { set_sort(*a, store::Sort(i)); });
        rows_.action("Search", search_, "type", [this, a] { ask_search(*a); });
        if (const auto [what, why] = empty_text(app); !what.empty()) {
            rows_.info(what, why).bad = failed(app);
            if (failed(app)) rows_.action("Try again", "", "try again", [a] { shop(*a).refresh(); });
        }
        for (const int i : chosen_) {
            const Mod& m = s.mods()[size_t(i)];
            const std::string state = badge(app, m);
            PageRow& r = rows_.action(m.name, (state.empty() ? "" : state + "   ") + store::size_text(m.size), "details", [this, slug = m.slug] { open_mod(slug); });
            if (const Act act = act_of(app, m); act != Act::None) r.other = [this, a, m] { do_act(*a, m); }, r.other_hint = act_name(act);
            row_slugs_.resize(rows_.rows.size()), row_slugs_.back() = m.slug;
        }
    }

    void show(App& app, double dt, bool keys) {
        if (grid() && NativePage::on()) {
            native_grid(app, dt, keys);
            if (NativePage::on()) return;
        }
        build(app);
        if (NativePage::on()) {
            NativePage::Look l;
            l.place = slug_.empty() ? "store/installed" : "store/" + slug_;
            l.title = "Mod Store", l.side = side_text(app), l.cut = cut_ > 0;
            l.window = !slug_.empty() ? (mod_here_ ? mod_here_->name : "Mod") : "Installed   " + std::to_string(mod_store().installed(app).size());
            if (slug_.empty()) l.tabs = tab_names(app), l.tab = tab_;
            l.message = message_, l.bad = bad_, l.help = kDisclaimer;
            l.aside.shown = !slug_.empty() && mod_here_.has_value(); // (what is installed has its words there)
            if (const Mod* m = shown(app)) {
                l.aside.name = m->name;
                l.aside.lines = {"Version " + m->version + "   " + store::size_text(m->size), failed_job(app, *m) ? "It could not be installed" : state_text(app, *m)};
            }
            l.paint = [this](App& a, Ui& ui, const std::string& place, const gt3r::UiRect& at) { paint(a, ui, place, at); };
            const NativePage::Did did = native_.update(app, dt, l, rows_, keys);
            if (NativePage::on()) {
                if (did.tab >= 0 && did.tab <= kInstalledTab && slug_.empty()) turn(app, did.tab);
                else if (did.back) back(app);
                return;
            }
        }
        if (keys) own_update(app);
    }

    // ---- the app's own drawing

    void own_update(App& app) {
        const MenuInput& m = app.menu();
        if (slug_.empty()) {
            for (const Pointer& a : app.pointer()) {
                if (a.kind != Pointer::Kind::Click) continue;
                for (int i = 0; i <= kInstalledTab; ++i)
                    if (tabs_[i].contains(a.x, a.y)) return turn(app, i);
            }
            if (m.pressed(PadButton::L1) || m.pressed(PadButton::R1)) return turn(app, (tab_ + (m.pressed(PadButton::R1) ? 1 : kInstalledTab)) % (kInstalledTab + 1));
            if (grid() && m.pressed(PadButton::Select)) return next_sort(app);
            if (grid() && m.pressed(PadButton::Start)) return ask_search(app);
        }
        if (m.pressed(PadButton::Triangle)) return back(app);
        const int before = rows_.selected;
        rows_.update(app);
        if (rows_.selected != before) rested_ = 0;
        const Mod* on = shown(app);
        cursor_slug_ = on ? on->slug : "";
    }
    void own_render(App& app, Ui& ui) {
        page_header(app, ui, slug_.empty() ? "MOD STORE" : "MOD STORE  >  " + Ui::elide(mod_here_ ? mod_here_->name : "Mod", 300), side_text(app));
        for (gt3r::UiRect& t : tabs_) t = {};
        if (slug_.empty()) {
            float x = 20;
            const std::vector<std::string> names = tab_names(app);
            for (int i = 0; i <= kInstalledTab; ++i) {
                tabs_[i] = {x, 25, ui.tab_width(names[size_t(i)]), 17};
                ui.tab(x, 25, 17, names[size_t(i)], i == tab_, false);
                x += tabs_[i].w + 4;
            }
        }
        build(app);
        rows_.render(ui, slug_.empty() ? gt3r::UiRect{20, 48, 400, 17 * 16 + 1} : gt3r::UiRect{20, 28, 400, 17 * 17 + 1});
        if (const Mod* m = shown(app)) {
            const gt3r::UiRect at{430, 48, 190, 118};
            large(app, ui, *m, slug_.empty() ? 1 : picture_, at, !slug_.empty() || rested_ > 0.4), rating_strip(ui, *m, at, true);
            float y = 172;
            ui.text(430, y, Ui::elide(m->name, 190), colors::kText);
            for (const std::string& line : {"Version " + m->version + "   " + store::size_text(m->size), store::count_text(m->downloads) + " downloads", state_text(app, *m)}) ui.text(430, y += 12, Ui::elide(line, 190), colors::kDim);
        }
        if (field_.active() && !field_.keyboard_open()) ui.text(24, 327, Ui::elide("Look for a mod, then Enter: " + field_.text + "_", 590), colors::kAccent);
        else if (!message_.empty()) ui.text(24, 327, Ui::elide(message_, 590), bad_ ? colors::kBad : colors::kGood);
        else ui.text(24, 327, kDisclaimer, colors::kDim);
        const std::string hint = rows_.hint();
        ui.footer(hint + (hint.empty() ? "" : "  ") + (slug_.empty() ? "{L1} {R1}: kind  " : "") + "{Triangle}: back");
    }

    // ---- a picture over the whole screen

    void view(App& app) {
        const MenuInput& m = app.menu();
        int by = m.horizontal();
        bool close = m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle) || m.pressed(PadButton::Cross);
        for (const Pointer& a : app.pointer()) close = close || a.kind == Pointer::Kind::Click || a.kind == Pointer::Kind::Back;
        if (by) picture_ = (picture_ - 1 + by + viewer_pictures_) % viewer_pictures_ + 1;
        if (close || !mod_here_) viewer_ = false;
    }
    void draw_viewer(App& app, Ui& ui) {
        ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0});
        if (mod_here_) large(app, ui, *mod_here_, picture_, {0, 0, ui.width(), float(Ui::kHeight)}, true);
        if (viewer_pictures_ > 1) ui.footer("{Left/Right}: " + std::to_string(picture_) + " of " + std::to_string(viewer_pictures_) + "  {Triangle}: back");
    }

    NativePage native_;
    PageRows rows_;
    PageQuestion question_;
    TextField field_;
    PictureWall wall_;
    StarRow stars_;
    RateBox rate_;
    std::string voted_; // the mod whose vote is under way
    DragScroll drag_;
    gt3r::UiRect tabs_[kInstalledTab + 1] = {}, cards_at_{};

    int tab_ = 0, cut_ = 0;
    store::Sort sort_ = store::Sort::Downloads;
    std::string search_, slug_; // slug_: the mod whose page is open
    std::vector<int> chosen_;   // the tab's or the search's, places in the list
    int cursor_ = -1, first_ = 0, moved_ = 0; // of chosen_; the first line of cards shown
    std::string cursor_slug_;
    double rested_ = 0; // seconds the cursor has been where it is
    int serial_ = -1;
    bool asked_site_ = false;
    std::optional<Mod> mod_here_;
    std::vector<std::string> row_slugs_; // the mod a row is of
    int back_row_ = 0, back_first_ = 0;
    int picture_ = 1, viewer_pictures_ = 1;
    bool viewer_ = false;
    std::map<std::string, Stage> stages_; // the jobs' as last told
    std::string message_;
    bool bad_ = false;
};

} // namespace

std::unique_ptr<Screen> make_store_screen(App& app) { return std::make_unique<StoreScreen>(app); }

} // namespace gt4r
