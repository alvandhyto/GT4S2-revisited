#include "gt4r/app/mod_store.h"

#include "gt4r/app/app.h"
#include "gt4r/save/host_files.h"

#include "base/config.h"
#include "base/log.h"
#include "vfs/vfs.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>

namespace gt4r {

// (a car or course fetched for a race online: the races keep those up to date)
static bool of_a_race(const std::string& folder) { return folder.starts_with("dl-"); }

ModStore& mod_store() {
    static ModStore m;
    return m;
}

bool ModStore::checks(App& app) { return gt3r::to_lower(app.config().get("store", "update_check").value_or("on")) != "off"; }
void ModStore::set_checks(App& app, bool on) {
    app.config().set("store", "update_check", on ? "on" : "off");
    app.save_config();
}

store::Store& ModStore::store(App& app) {
    if (!store_) store_ = std::make_unique<store::Store>(app.data_dir(), app.mods_dir());
    return *store_;
}

void ModStore::startup(App& app, bool network) {
    if (!network || !checks(app) || !app.vfs()) return;
    const auto& mods = app.vfs()->mods();
    if (std::any_of(mods.begin(), mods.end(), [](const gt3r::ModInfo& m) { return !of_a_race(m.id); })) store(app).open_saved(true);
}

void ModStore::poll(App& app) {
    const bool may = std::exchange(may_install_, false);
    if (!store_) return;
    if (may)
        for (const store::Job& j : store_->jobs())
            if (j.stage == store::Job::Stage::Ready) app.course_ahead().forget(); // (it may be reading the mod that is replaced)
    store_->poll(may);
    if (store_->take_installed() && app.vfs()) app.rescan_mods();
    match(app);
}

void ModStore::shutdown() { matcher_.reset(), store_.reset(); }

void ModStore::match(App& app) {
    if (matcher_) matcher_->poll();
    if (matching_ || !app.vfs() || store_->list() != store::Store::List::Ready) return;
    if (matched_vfs_ == app.vfs() && matched_generation_ == app.mods_generation() && matched_list_ == store_->list_serial()) return;
    matched_vfs_ = app.vfs(), matched_generation_ = app.mods_generation(), matched_list_ = store_->list_serial();
    std::vector<store::LocalFolder> folders;
    for (const gt3r::ModInfo& m : app.vfs()->mods()) {
        if (of_a_race(m.id)) continue;
        const std::optional<std::string> t = host::read_text(m.root + "/" + store::kRecordFile);
        const std::optional<store::Record> r = t ? store::read_record(*t) : std::nullopt;
        if (!r || r->own_version != m.version) folders.push_back({m.id, m.root, "", "", "", {}});
    }
    if (folders.empty()) return;
    if (!matcher_) matcher_ = std::make_unique<store::Worker>(1);
    matching_ = true;
    matcher_->add([this, folders = std::move(folders), mods = store_->mods(), file = app.data_dir() + "mod-store-known.json"](http::Client&, const store::Worker::Stop& stop) mutable -> store::Worker::Done {
        auto found = std::make_shared<std::map<std::string, store::Match>>();
        const u64 from = SDL_GetTicks();
        try {
            for (store::LocalFolder& f : folders) {
                if (stop()) return {};
                store::look(f);
            }
            const std::string before = host::read_text(file).value_or("");
            store::KnownFolders known = store::read_known(before);
            *found = store::match_folders(mods, folders, known);
            if (const std::string after = store::write_known(known); after != before && !known.empty()) host::write_safely(file, {reinterpret_cast<const u8*>(after.data()), after.size()});
        } catch (const std::exception& e) {
            LOG_WARN("Mod store: the mods installed by hand cannot be compared: %s", e.what());
        }
        LOG_INFO("Mod store: %zu of %zu folders installed by hand are on the site (%d ms)", found->size(), folders.size(), int(SDL_GetTicks() - from));
        return [this, found] { matching_ = false, matches_ = std::move(*found), vfs_ = nullptr; };
    });
}

const std::vector<store::Installed>& ModStore::installed(App& app) {
    if (!app.vfs()) return installed_.clear(), vfs_ = nullptr, installed_;
    if (vfs_ == app.vfs() && generation_ == app.mods_generation()) return installed_;
    vfs_ = app.vfs(), generation_ = app.mods_generation(), updates_list_ = -1;
    std::vector<store::Folder> folders;
    for (const gt3r::ModInfo& m : app.vfs()->mods()) {
        store::Folder f{m.id, m.name, m.version, m.author, std::nullopt, {}};
        if (const std::optional<std::string> t = host::read_text(m.root + "/" + store::kRecordFile)) f.record = store::read_record(*t);
        if (const auto at = matches_.find(m.id); at != matches_.end() && (!f.record || f.record->own_version != m.version)) {
            using Fit = store::Match::Fit;
            using Link = store::Folder::Link;
            f.record = at->second.record, f.record->own_version = m.version;
            f.link = at->second.fit == Fit::Same ? Link::Same : at->second.fit == Fit::Older ? Link::Older : Link::Unsure;
        }
        folders.push_back(std::move(f));
    }
    return installed_ = store::installed_mods(folders);
}

const store::Installed* ModStore::installed(App& app, const std::string& slug) {
    for (const store::Installed& i : installed(app))
        if (i.record && i.record->slug == slug) return &i;
    return nullptr;
}

const store::Mod* ModStore::update(App& app, const store::Installed& mod) {
    const store::Mod* site = mod.record ? store(app).find(mod.record->slug) : nullptr;
    return site && !(mod.unsure && mod.record->id) && store::is_update(*site, *mod.record) ? site : nullptr;
}

int ModStore::updates(App& app) {
    if (!store_) return 0;
    const std::vector<store::Installed>& in = installed(app);
    if (updates_list_ != store_->list_serial()) {
        updates_list_ = store_->list_serial();
        updates_ = int(std::count_if(in.begin(), in.end(), [&](const store::Installed& i) { return update(app, i) != nullptr; }));
    }
    return updates_;
}

std::string ModStore::note(App& app) {
    if (!store_) return {};
    for (const store::Job& j : store_->jobs()) {
        if (j.stage == store::Job::Stage::Asking) return "A question";
        if (j.stage == store::Job::Stage::Downloading && j.total()) return "Downloading " + std::to_string(j.done() * 100 / j.total()) + "%";
        if (!j.ended() && j.stage != store::Job::Stage::Waiting) return "Installing";
    }
    const int n = updates(app);
    return !n ? std::string() : std::to_string(n) + (n == 1 ? " update" : " updates");
}

} // namespace gt4r
