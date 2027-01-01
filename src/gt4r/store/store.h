#pragma once

// The mod store (docs/specs/mod-store.md): the site's list, a mod's page and pictures, the player's votes, and the downloads, which end in the game's own
// way of installing a .zip (the engine's vfs/mod_archive.h). Everything slow runs on threads; the caller polls once a frame.
//
// A mod is changed only by install(), which only the player's choice calls.

#include "gt4r/store/catalog.h"
#include "gt4r/store/records.h"
#include "gt4r/store/votes.h"
#include "gt4r/store/worker.h"

#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace gt4r::store {

inline constexpr const char* kSite = "https://gtmods.site";
// The site asked: $GT4R_STORE_URL when it is one that may be (http::allowed; the tests' own server), else kSite.
std::string site_address();

struct Picture {
    int width = 0, height = 0;
    std::vector<u32> rgba; // R, G, B, A bytes in memory order
};
// `number` 0: the small one of a card, 1 .. 5: the mod's pictures.
struct PictureKey {
    s64 version = 0;
    int number = 0;
    auto operator<=>(const PictureKey&) const = default;
};
inline constexpr int kCardSide = 240, kPictureSide = 960;
// A picture file of the site's as shown, at most `side` long. Throws FormatError for a damaged one or one too large to open.
Picture open_picture(ByteSpan file, int side);

struct Job {
    enum class Stage { Waiting, Downloading, Checking, Asking, Ready, Unpacking, Installed, Failed, Cancelled };
    Mod mod;
    Stage stage = Stage::Waiting;
    std::string error;                  // Failed
    std::vector<std::string> replaces;  // Asking: what is there already and did not come from this mod
    std::vector<std::string> folders;   // Installed
    std::vector<std::string> before;    // the mod's folders of the version it takes the place of
    bool ended() const { return stage >= Stage::Installed; }

    struct Progress;
    std::shared_ptr<Progress> progress;
    u64 done() const, total() const;
};

class Store {
public:
    // `data_dir` ends in a slash. The folder `data_dir`mods-download is the store's own.
    Store(std::string data_dir, std::string mods_dir, std::string site = site_address());
    ~Store();

    // Takes what the threads have done. `may_install`: a downloaded mod may move into the mods folder now (not in a race).
    void poll(bool may_install);

    // ---- the list
    enum class List { None, Loading, Ready, Failed };
    void refresh();                 // asks the site
    void open_saved(bool and_check); // the list kept from before, at once; and_check: the site asked when it is over 12 hours old
    List list() const { return list_; }
    bool loading() const { return loading_; }
    bool fresh() const;             // the site answered in the last ten minutes
    const std::string& list_error() const { return list_error_; } // (kept beside an earlier list too)
    const std::vector<Mod>& mods() const { return mods_; }
    int list_serial() const { return list_serial_; }
    const Mod* find(const std::string& slug) const;

    // ---- a mod's page, asked for when it is not here yet
    struct Page {
        bool ready = false, asked = false;
        std::string error;
        Details details;
    };
    const Page& page(const Mod& mod, bool again = false);

    // ---- the player's stars for a mod
    struct Vote {
        int stars = 0;      // 0: none given
        bool sending = false, sent = false; // sent: the last one arrived
        std::string error;  // why the last one did not
    };
    bool rates() const { return rates_; }  // the site has ratings (an older one has none)
    Vote vote(const std::string& slug);
    void rate(const Mod& mod, int stars);  // 1 .. 5 in the place of an earlier vote, 0 takes it back

    // ---- pictures: asked for each frame they are wanted; Ready hands it over, once
    enum class PictureState { Loading, Ready, Missing };
    PictureState picture(const PictureKey& key, Picture& out);

    // ---- installing, one after the other (the site gives one file at a time)
    void install(const Mod& mod, std::vector<std::string> before = {});
    void cancel(const std::string& slug);
    void answer(const std::string& slug, bool replace); // to Asking
    void forget(const std::string& slug);               // an ended one
    const Job* job(const std::string& slug) const;
    const std::deque<Job>& jobs() const { return jobs_; }
    bool busy() const; // a download, or one waiting
    // True once after mods were installed: the mods folder is to be read again.
    bool take_installed() { return std::exchange(installed_, false); }

private:
    struct Pending;
    Job* find_job(const std::string& slug);
    void download(Job& j);
    void unpack(Job& j);
    void take_list(std::vector<Mod> mods);
    Votes& votes();
    bool keep_votes();

    std::string data_dir_, mods_dir_, site_;
    List list_ = List::None;
    bool loading_ = false, installed_ = false;
    std::string list_error_;
    std::vector<Mod> mods_;
    std::map<std::string, int, std::less<>> places_;
    int list_serial_ = 0;
    u64 answered_ = 0; // SDL_GetTicks() of the site's last list, 0 none
    std::map<std::string, Page> pages_;
    bool rates_ = false;
    std::optional<Votes> votes_;         // as in the data folder, once looked at
    std::map<std::string, Vote> voting_; // those sent since the start
    struct Shelf {
        bool loading = true, missing = false, kept = false; // kept: missing for good
        u64 at = 0;
        Picture picture;
    };
    std::map<PictureKey, Shelf> shelf_;
    int fetching_ = 0;
    std::deque<Job> jobs_;
    std::map<std::string, std::shared_ptr<Pending>> pending_;
    // (last, so that their threads end first)
    Worker lists_{2}, pictures_{3}, files_{1};
};

} // namespace gt4r::store
