#pragma once

// The installed mods' dealerships for a campaign: which mod cars each dealer of Gran Turismo mode would sell outside a campaign
// (menu/mod_car_lists.cpp's rules), and the edit that puts them in a campaign's stock or takes them out.

#include "gt4r/campaign/authoring.h"
#include "gt4r/formats/db/mod_car_kits.h"

#include <set>

namespace gt4r::campaign {

struct ModCounter {
    std::string maker, page;       // "ferrari", "new" / "legendary" / "complete"
    bool mod_maker = false;        // a maker of a mod's (makers/<key>.ini), not the disc's
    std::vector<std::string> cars; // a car's body kits right after it
    std::string key() const { return maker + "." + page; }
};
std::vector<ModCounter> mod_counters(const Catalog& catalog, db::SpecDb& db);

// How many of the counter's cars the campaign sells there.
size_t stocked(const Resolved& campaign, const ModCounter& counter);
// The files that change to sell all of these counters' cars, or none of them. A list left with no car goes, unless it is the
// disc's or another campaign's stock.
Draft::Edit mod_dealer_edit(const Draft& draft, const Resolved& campaign, const std::vector<ModCounter>& counters, bool sell);

// The body kits the campaign's dealer pages choose between (menu/dealer_kits.h): a kit sold at every counter its car is, and
// only there. Any other stands on its list as a car.
db::KitGroups campaign_kits(const std::vector<Dealer>& dealers, const db::KitGroups& all);

} // namespace gt4r::campaign
