#pragma once

// The mod store's list (docs/specs/mod-store.md): the mods gtmods.site has for this game, what kinds there are, how they are
// sorted and looked for, and which of two versions is newer. No network, threads or screen in here.

#include "gt4r/base/types.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r::store {

// The site's name for this game's mods; anything of another game in an answer is left out.
inline constexpr const char* kGame = "gt4r";

// The store's tabs. GT4 Rebadged (a collection of some 800 small PCSX2 retextures) has one of its own, as on the site: its mods
// would bury the others.
enum class Type { Cars, Courses, Liveries, Textures, Sounds, Gameplay, Extras, Rebadged };
inline constexpr int kTypes = 8;
const char* type_name(Type t);

// A folder the game makes of a mod's archive, as the site describes it (match.h).
struct ModFolder {
    std::string id, name, version, print;
    std::vector<std::string> cars; // labels, lower case, sorted
};

struct Mod {
    s64 id = 0; // the newest version's on the site: it grows with every upload
    std::string slug, name, make, version, sha256;
    std::string author; // "" when the list did not say
    std::string updated; // "2026-12-20", "" unknown
    u64 size = 0;
    int downloads = 0;
    int pictures = -1; // -1: the list did not say
    int votes = -1;    // -1: the site has no ratings (an older one)
    float rating = 0;  // the average in half stars, with votes only
    double score = 0;  // what "Highest rated" sorts by: the site makes it, so that one 5 is not above many good votes
    Type type = Type::Extras;
    std::vector<ModFolder> folders; // empty: the list did not say
};

struct Details {
    std::string slug, author, description, changes, license;
    s64 id = 0;
    int pictures = 0;
};

// The answers of the site; each throws FormatError when it is not one. Mods that could not be shown or fetched (no id, an odd
// slug, a size of nothing, a bad checksum) are left out.
std::vector<Mod> parse_store(std::string_view json);     // /api/v1/store/gt4r
std::vector<Mod> parse_mods_page(std::string_view json); // /api/v1/mods?game=gt4r
// A list as parse_store reads it, to keep for the next start.
std::string write_store(const std::vector<Mod>& mods);
// A mod's rating as the site has it after a vote, into `mod`; the stars the site has of this player.
int parse_rating(std::string_view json, Mod& mod);
Details parse_details(std::string_view json);            // /api/v1/mods/gt4r/<slug>

bool good_slug(std::string_view slug);
bool good_sha256(std::string_view hex);

// (the site's own, in its order, and the largest)
enum class Sort { Newest, Rated, Downloads, Name, Oldest, Size };
inline constexpr int kSorts = 6;
const char* sort_name(Sort s);

// The mods of `type` that have every word of `search` in their name, author or make (letters' case and accents apart), as places
// in `mods`. A search looks through every type.
std::vector<int> choose(const std::vector<Mod>& mods, Type type, Sort sort, std::string_view search);

// Where the cards stand: the cursor's card and the first line shown, of `count` cards in lines of `columns`, `lines` of them in view.
struct Shelf {
    int cursor = -1, first = 0;
    bool operator==(const Shelf&) const = default;
};
// The cursor moved `by` cards, a whole view of them turning the page. The first line is one there is, whatever it was before.
Shelf shelf_moved(Shelf at, int by, int count, int columns, int lines);

// Whether `a` is a newer version than `b`: 1.10 over 1.9, 2.0 over 2.0-rc1, v1.1 over 1.0; not 1.0.0 over 1.0.
bool newer_version(std::string_view a, std::string_view b);

// A text of the site's for the disc's fonts: typographic signs as plain ones, emoji and control characters left out.
std::string plain_text(std::string_view text, bool keep_lines = false);
std::string size_text(u64 bytes);  // "982 MB"
std::string count_text(int count); // "1,104"
std::string votes_text(int votes); // "1 vote"
std::string stars_text(float stars); // "4.5", "4"

// A JPEG's size by its header; nullopt when it is none.
struct PictureSize {
    int width = 0, height = 0;
};
std::optional<PictureSize> jpeg_size(ByteSpan file);
// A picture made smaller to `side` at its longest, never larger.
void shrink(std::vector<u32>& rgba, int& width, int& height, int side);

} // namespace gt4r::store
