#pragma once

// Which mod of the site a mods folder came from: a small file the store leaves in each folder it installs. The file goes with the
// folder: a mod removed, or replaced by hand (its whole folder), has none left. Folders without one were installed by hand, and are
// compared with the site's list (match.h).

#include "gt4r/store/catalog.h"

#include <optional>
#include <string>
#include <vector>

namespace gt4r::store {

inline constexpr const char* kRecordFile = ".gtmods-store.json";

struct Record {
    s64 id = 0; // the site's version
    std::string slug, name, version, sha256;
    std::string own_version; // the folder's mod.ini's when it was installed
};
std::string write_record(const Record& r);
std::optional<Record> read_record(std::string_view json); // nullopt: none of ours

// A folder of mods/, as the game's mod scan has it.
struct Folder {
    std::string id, name, version, author;
    std::optional<Record> record;
    // The record is a match (match.h), not the store's own: how sure it is.
    enum class Link { Store, Same, Older, Unsure } link = Link::Store;
};
// What the Installed page lists: a mod of the site with its folders, or one folder installed by hand.
struct Installed {
    std::vector<std::string> folders;
    std::string name, version, author;
    std::optional<Record> record; // nullopt: by hand and not one of the site's, or changed by hand since (its mod.ini has another version now)
    bool by_hand = false;         // a match, and not known to be the site's file: the player's own changes may be in it
    bool unsure = false;          // it is not the site's file, and nothing says which is newer
};
std::vector<Installed> installed_mods(const std::vector<Folder>& folders);

// Whether the site's version of a mod is an update of the installed one: uploaded later, another file, and not named as an older
// version. An installed one with the id 0 is known to be older (match.h).
bool is_update(const Mod& site, const Record& installed);

} // namespace gt4r::store
