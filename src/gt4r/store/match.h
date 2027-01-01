#pragma once

// Which mods of the site are here already though the store did not install them (docs/specs/mod-store.md): the site's list says what
// folders each mod has, with their cars, and a print of their files; what is in the mods folder is compared with that here. The
// site is not told. Reading the folders is slow: on a thread.

#include "gt4r/store/records.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gt4r::store {

struct LocalFolder {
    std::string id, root; // the folder in mods/, and its path
    // By look(): its mod.ini's, its cars' labels (lower case, sorted), and its print.
    std::string name, version, print;
    std::vector<std::string> cars;
};
// Reads a folder. The print names its content by its files' paths and sizes, as the site's does (modfolders.go): without mod.ini,
// which the game writes the mods' order in, and hidden files. "" when there are no files.
void look(LocalFolder& f);

// A folder installed by hand whose content was once the site's: known by its print, so an update is seen whatever its author calls it.
struct Known {
    std::string print;
    Record record;
};
using KnownFolders = std::map<std::string, Known>; // by folder
std::string write_known(const KnownFolders& known);
KnownFolders read_known(std::string_view json); // (damaged: none)

struct Match {
    Record record;
    // Same: the site's newest file, or one the site had before (record.id says which). Older: it has a lower version than the site's
    // (record.id 0). Unsure: the same mod, but not the same content, and its version does not say which is newer.
    enum class Fit { Same, Older, Unsure } fit = Fit::Unsure;
};
// By folder: what each is on the site. Left out: what matches nothing there, or several mods equally well. New prints go to `known`.
std::map<std::string, Match> match_folders(const std::vector<Mod>& mods, const std::vector<LocalFolder>& folders, KnownFolders& known);

} // namespace gt4r::store
