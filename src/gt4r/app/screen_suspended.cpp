#include "gt4r/app/suspend_resume.h"

#include "base/build_info.h"
#include "base/log.h"
#include "app/launcher.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/race/suspend_ux.h"
#include "gt4r_version.h"
#include "vfs/mod_manifest.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <ctime>

namespace gt4r {

namespace {

namespace rs = race::suspend;
namespace xs = gt3r::sim::exact::suspend;

u64 fnv1a_mix(u64 h, std::string_view s) {
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

std::string region_code_of(const std::string& r) { return r; }

void fill_disc_digest(std::array<u8, 8>& out, const std::string& hex) {
    for (size_t i = 0; i < out.size(); ++i) {
        const size_t at = i * 2;
        if (at + 1 >= hex.size()) break;
        auto nib = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        const int hi = nib(hex[at]), lo = nib(hex[at + 1]);
        if (hi < 0 || lo < 0) return;
        out[i] = u8(hi * 16 + lo);
    }
}

class SuspendedScreen : public Screen {
public:
    explicit SuspendedScreen(App& app) { refresh(app, true); }

    bool menu_input_any_device() const override { return true; }

    bool landscape_ui() const override { return !NativePage::on(); }
    bool follows_aspect() const override { return NativePage::on(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }

    void update(App& app, double dt) override {
        const bool changed = refresh(app, false);
        if (NativePage::ready(app)) {
            const bool back = native(app, dt);
            if (back) return app.pop();
            if (NativePage::on()) return;
        }
        if (changed) return;
        using Result = gt3r::ResumeMenu::Result;
        const int before = menu_.index();
        const Result result = menu_.update(app.menu(), app.pointer(), dt);
        if (menu_.index() != before) error_.clear();
        if (result == Result::Back) return app.pop();
        if (result == Result::Wait) return;
        const auto& run = runs_[size_t(menu_.index())];
        if (result == Result::Remove) {
            remove(app, run.probe.resume->run_id, run.older_format());
        } else if (!run.older_format()) resume_selected(app, run);
    }

    void render(App& app, Ui& ui) override {
        if (NativePage::on()) {
            native_.render(app, ui);
            if (question_.open()) question_.render(ui);
            return;
        }
        menu_.render(ui, error_, "No suspended races. Pause a race and choose Suspend & Exit.");
    }

private:
    // On the game's own page (app/rspec_face.h): a row for each race, Square takes one away. True: back.
    bool native(App& app, double dt) {
        const bool asked = question_.open();
        if (asked) question_.update(app, dt), refresh(app, false);
        rows_.rows.clear();
        int resume = -1;
        for (size_t i = 0; i < runs_.size(); ++i) {
            const rs::SuspendedRun& run = runs_[i];
            const u64 id = run.probe.resume ? run.probe.resume->run_id : 0;
            const bool older = run.older_format();
            PageRow& r = rows_.action(rs::run_title(run), older ? "from an older version" : "", older ? "" : "resume", [&resume, i, older] { if (!older) resume = int(i); });
            r.tag = rs::run_detail(run), r.help = older ? older_note(run) : rs::run_title(run) + ".   " + rs::run_detail(run);
            r.other_hint = "delete", r.other = [this, &app, id, older, title = rs::run_title(run)] {
                question_.ask("Delete this race?", {title, "It cannot be brought back."}, "Delete", "Keep", [this, &app, id, older] {
                    remove(app, id, older);
                });
            };
        }
        if (runs_.empty()) {
            rows_.info("No suspended races.", "");
            rows_.info("Pause a race and choose Suspend & Exit.", "");
        }
        NativePage::Look l;
        l.place = "suspended", l.title = "Resume Race", l.window = "Choose a race to go on with", l.message = error_, l.bad = true;
        const NativePage::Did did = native_.update(app, dt, l, rows_, !asked);
        rows_.rows.clear(); // (they hold this turn's places)
        if (resume >= 0 && resume < int(runs_.size())) resume_selected(app, rs::SuspendedRun(runs_[size_t(resume)]));
        return did.back;
    }

    void remove(App& app, u64 id, bool older) {
        if (!suspend_saves_of(app).remove_run(id, older ? rs::RunList::IncludeOlder : rs::RunList::Current)) error_ = "Could not delete the suspended race.";
        else refresh(app, true);
    }
    // What stands by a race another version saved: this one can only delete it.
    static std::string older_note(const rs::SuspendedRun& run) {
        const std::string& version = run.probe.identity->app_version;
        return !version.empty() && version.size() <= 24 && version.find_first_not_of("0123456789.") == std::string::npos
                   ? "Saved by GT4 R-Spec " + version + ". Use that version to resume this race."
                   : rs::failure_message(rs::FailureKind::IncompatibleBuild);
    }

    bool refresh(App& app, bool force) {
        const rs::SuspendSaves saves = suspend_saves_of(app);
        const std::string now = saves.stamp();
        if (!force && now == stamp_) return false;
        stamp_ = now;
        error_.clear();
        runs_ = saves.runs(rs::RunList::IncludeOlder);
        std::vector<gt3r::ResumeMenu::Item> items;
        for (const auto& run : runs_) {
            const std::string warning = run.older_format() ? older_note(run) : std::string();
            items.push_back({run.probe.resume->run_id, rs::run_title(run), rs::run_detail(run), warning});
        }
        menu_.assign(std::move(items));
        return true;
    }

    void resume_selected(App& app, const rs::SuspendedRun& run) {
        error_.clear();
        if (!app.disc() || app.disc()->info().game == Game::Prologue) {
            error_ = rs::failure_message(rs::FailureKind::UnsupportedMode);
            return;
        }
        const rs::SuspendSaves saves = suspend_saves_of(app);
        std::string io_err;
        const std::optional<gt3r::race::suspend::RecoveredCheckpoint> rec = saves.store(run.kind).read(&io_err);
        if (!rec) {
            LOG_WARN("Resume: read failed: %s", io_err.c_str());
            error_ = rs::failure_message(rs::FailureKind::CorruptCheckpoint);
            return;
        }
        rs::Checkpoint cp;
        try {
            cp = rs::parse_checkpoint(rec->bytes);
        } catch (const std::exception& e) {
            LOG_WARN("Resume: parse failed: %s", e.what());
            error_ = rs::failure_message(rs::FailureKind::CorruptCheckpoint);
            return;
        }
        if (!check_suspend_identity(app, cp.identity, &error_)) return;
        if (!rs::valid_launch_context(cp.context, cp.launch, &error_)) return;

        if (cp.launch.career_linked) {
            app.push(make_resumed_game_screen(app, std::move(cp)));
            return;
        }
        try {
            std::unique_ptr<Screen> race = make_suspended_race_screen(app, std::move(cp));
            if (!race) {
                error_ = rs::failure_message(rs::FailureKind::RestoreFailed);
                return;
            }
            app.push(std::move(race));
        } catch (const std::exception& e) {
            LOG_WARN("Resume: failed to build race: %s", e.what());
            error_ = rs::failure_message(rs::FailureKind::RestoreFailed);
        }
    }

    std::vector<rs::SuspendedRun> runs_;
    std::string stamp_;
    gt3r::ResumeMenu menu_;
    std::string error_;
    NativePage native_;
    PageRows rows_;
    PageQuestion question_;
};

} // namespace

xs::Identity build_suspend_identity(App& app, u32 tick_hz) {
    xs::Identity id;
    const gt3r::BuildInfo& bi = gt3r::build_info();
    id.app_version = GT4R_VERSION;
    id.git_commit = bi.source.revision;
    id.git_dirty = bi.source.state == gt3r::TreeState::Clean ? 0 : bi.source.state == gt3r::TreeState::Modified ? 1 : 2;
    id.platform = bi.platform.empty() ? std::string(SDL_GetPlatform()) : bi.platform;
    id.created_unix_seconds = u64(std::time(nullptr));
    id.tick_hz = tick_hz;
    if (const Disc* disc = app.disc()) {
        const DiscInfo& d = disc->info();
        id.disc_key = d.key;
        fill_disc_digest(id.disc_digest, d.digest);
        id.disc_serial = d.serial;
        id.disc_version = d.version;
        id.video_mode = d.video.find("PAL") != std::string::npos ? 2 : d.video.find("NTSC") != std::string::npos ? 1 : 0;
        id.region_key = region_code_of(d.region);
        id.disc_modified = d.modified;
        id.program_fingerprint = fnv1a_mix(14695981039346656037ull, d.serial + ":" + d.version + ":" + d.digest);
    }
    if (const gt3r::Vfs* vfs = app.vfs()) {
        const gt3r::vfs::StructuralModManifest manifest = gt3r::vfs::structural_mod_manifest(vfs->mods());
        id.mod_manifest_kind = gt3r::vfs::StructuralModManifest::kKind;
        id.mod_manifest_sha256 = rs::sha256_array(manifest.sha256);
        for (const gt3r::vfs::StructuralModManifestEntry& m : manifest.active)
            id.mods.push_back({m.id, m.version, m.priority});
    }
    return id;
}

bool check_suspend_identity(App& app, const xs::Identity& saved, std::string* error) {
    const xs::Identity cur = build_suspend_identity(app, saved.tick_hz);
    if (saved.app_version != cur.app_version ||
        (!saved.git_commit.empty() && !cur.git_commit.empty() && saved.git_commit != cur.git_commit)) {
        if (error) *error = rs::failure_message(rs::FailureKind::IncompatibleBuild);
        return false;
    }
    if (saved.disc_key != cur.disc_key || saved.disc_digest != cur.disc_digest) {
        if (error) *error = rs::failure_message(rs::FailureKind::IncompatibleDisc);
        return false;
    }
    if (saved.mod_manifest_sha256 != cur.mod_manifest_sha256) {
        if (error) *error = rs::failure_message(rs::FailureKind::IncompatibleMods);
        return false;
    }
    return true;
}

rs::SuspendSaves suspend_saves_of(App& app) {
    return rs::SuspendSaves(app.data_dir(), app.disc() ? app.disc()->info().key : std::string());
}

bool has_suspended_run(App& app) { return !suspend_saves_of(app).runs().empty(); }

void end_suspended_run(App& app, u64 run_id) {
    if (run_id != 0) suspend_saves_of(app).remove_run(run_id);
}

std::unique_ptr<Screen> make_suspended_screen(App& app) { return std::make_unique<SuspendedScreen>(app); }

void SuspendPrompt::open(const rs::SuspendedRun& run) {
    run_id_ = run.probe.resume ? run.probe.resume->run_id : 0;
    choice_ = Choice::None;
    PageQuestion::Question q;
    q.title = "Suspended Race", q.yes = "Resume", q.other = "Start New Race", q.no = "Cancel", q.yes_first = true;
    const std::string title = rs::run_title(run); // "course / car - lap 3"
    const size_t cut = title.find(" / ");
    q.lines = {title.substr(0, cut)};
    if (cut != std::string::npos) q.lines.push_back(title.substr(cut + 3));
    q.lines.push_back("Starting a new race deletes it.");
    q.on_yes = [this] { choice_ = Choice::Resume; };
    q.on_other = [this] { choice_ = Choice::StartAnyway; };
    q.on_no = [this] { choice_ = Choice::Cancel; };
    question_.ask(std::move(q));
}

SuspendPrompt::Choice SuspendPrompt::update(App& app, double dt) {
    question_.update(app, dt);
    return std::exchange(choice_, Choice::None);
}

} // namespace gt4r
