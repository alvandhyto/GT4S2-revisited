#pragma once

// The mod store in the app (docs/specs/mod-store.md): the one store::Store, kept while the game runs so that a download goes on when
// its page is left, what of the mods folder came from it, and the word that there are updates. The page: screen_store.cpp.

#include "gt4r/store/match.h"
#include "gt4r/store/store.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gt4r {

class App;
class Screen;

class ModStore {
public:
    // At the start: with mods installed, by the store or by hand, and [store] update_check not "off", the site's list is looked at (the
    // kept one when it is under 12 hours old). A player without any never asks the site.
    void startup(App& app, bool network = true);
    void poll(App& app); // every frame
    void shutdown();     // before the mods and the renderer go

    store::Store& store(App& app);
    // A page of the menus is open: what was downloaded may be installed (told each frame; never in a race).
    void may_install() { may_install_ = true; }

    const std::vector<store::Installed>& installed(App& app);
    const store::Installed* installed(App& app, const std::string& slug);
    // The site's newer version of an installed mod; null: none known.
    const store::Mod* update(App& app, const store::Installed& mod);
    int updates(App& app);
    // The home screen's and the Mods page's word: "2 updates", "Downloading 45%", "" nothing to say.
    std::string note(App& app);

    static bool checks(App& app); // [store] update_check (default on)
    static void set_checks(App& app, bool on);

private:
    void match(App& app); // the folders installed by hand compared with the site's list, on a thread

    std::unique_ptr<store::Store> store_;
    bool may_install_ = false;
    std::vector<store::Installed> installed_;
    u32 generation_ = 0;
    const void* vfs_ = nullptr;
    int updates_ = 0, updates_list_ = -1;
    std::map<std::string, store::Match> matches_; // by folder
    u32 matched_generation_ = 0;
    const void* matched_vfs_ = nullptr;
    int matched_list_ = -1;
    bool matching_ = false;
    std::unique_ptr<store::Worker> matcher_; // (last: its thread ends first)
};

ModStore& mod_store(); // the process-wide one

std::unique_ptr<Screen> make_store_screen(App& app);

} // namespace gt4r
