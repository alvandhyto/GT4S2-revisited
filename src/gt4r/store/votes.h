#pragma once

// The player's own stars for the site's mods, and how the site tells one player's votes apart without knowing who they are: this copy
// of the game makes a random secret, kept in the data folder, and votes for a mod with a key made from it and the mod's name. The key
// is another for every mod, so the site cannot even tell which votes are the same player's.

#include "gt4r/base/types.h"

#include <map>
#include <string>
#include <string_view>

namespace gt4r::store {

struct Votes {
    std::string secret; // 64 hex digits; "" until the first vote
    std::map<std::string, int, std::less<>> given; // by the mod's slug, 1 .. 5
};
Votes read_votes(std::string_view json); // none from a text that is not ours
std::string write_votes(const Votes& v);
std::string new_secret();
std::string voter_key(const std::string& secret, std::string_view slug);

} // namespace gt4r::store
