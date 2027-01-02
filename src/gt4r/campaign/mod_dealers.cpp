#include "gt4r/campaign/mod_dealers.h"

#include "gt4r/campaign/edit_event.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/formats/db/mod_makers.h"
#include "gt4r/formats/db/specdb.h"

#include <algorithm>

namespace gt4r::campaign {

namespace {

bool has(const std::vector<std::string>& list, const std::string& car) { return std::find(list.begin(), list.end(), car) != list.end(); }

const Dealer* at_counter(const Resolved& c, const ModCounter& counter) {
    for (const auto& d : c.dealers)
        if (d.maker == counter.maker && d.page == counter.page) return &d;
    return nullptr;
}

std::vector<std::string> labels(const Dealer& d) {
    std::vector<std::string> out;
    for (const auto& o : d.cars) out.push_back(o.car);
    return out;
}

} // namespace

std::vector<ModCounter> mod_counters(const Catalog& catalog, db::SpecDb& db) {
    const auto& mods = db.mod_cars();
    const auto& mod_makers = db.mod_makers();
    const auto* rows = db.table("GENERIC_CAR");
    const auto* ids = db.labels("GENERIC_CAR");
    if (mods.empty() || !rows || !ids) return {};
    auto makers = db.makers(), brands = db.tuners();
    for (const auto& m : mod_makers.makers()) makers[m.maker] = m.key, brands[m.tuner] = m.key;
    std::set<std::string> fresh, complete;
    for (const auto& s : catalog.stock) (s.page == "complete" ? complete : fresh).insert(s.maker);

    std::vector<const db::ModCarDef*> defs;
    for (const auto& label : mods.labels())
        if (const auto* def = mods.def(label)) defs.push_back(def);
    const auto groups = db::kit_groups(defs, [&](const std::string& label) { return ids->id(label).has_value(); });
    std::map<std::string, std::string> kit_of;
    for (const auto& [base, kits] : groups)
        for (const auto& k : kits)
            if (k.label != base && mods.def(base)) kit_of[k.label] = base;

    std::map<std::pair<std::string, std::string>, ModCounter> out;
    for (const auto* def : defs) {
        if (!def->for_sale || kit_of.count(def->label)) continue;
        const auto id = ids->id(def->label);
        const ByteSpan row = id ? rows->row(*id) : ByteSpan();
        if (row.size() < 0x18) continue;
        const auto m = makers.find(row[0x0F]), b = brands.find(row[0x10]);
        const auto choice = db::mod_car_dealer(b != brands.end() ? b->second : "", m != makers.end() ? m->second : "",
                                               [&](const auto& key) { return fresh.count(key) > 0; }, [&](const auto& key) { return complete.count(key) > 0; });
        using gt3r::data::DealerShelf;
        if (choice.shelf == DealerShelf::None) continue;
        const bool of_mod = mod_makers.by_key(choice.key) != nullptr;
        // (a maker with no dealer on this disc: nowhere to sell the car)
        if (!of_mod && !fresh.count(choice.key) && !complete.count(choice.key) && !catalog.hall("dealer:" + choice.key)) continue;
        std::vector<std::string> pages;
        if (choice.shelf == DealerShelf::BrandOther) pages = {"complete"};
        else {
            if (def->list_new) pages.push_back("new");
            if (def->list_legendary) pages.push_back("legendary");
        }
        for (const auto& page : pages) {
            auto& counter = out[{choice.key, page}];
            counter.maker = choice.key, counter.page = page, counter.mod_maker = of_mod;
            counter.cars.push_back(def->label);
            if (const auto kits = groups.find(def->label); kits != groups.end())
                for (const auto& k : kits->second)
                    if (k.label != def->label && !has(counter.cars, k.label)) counter.cars.push_back(k.label);
        }
    }
    std::vector<ModCounter> list;
    for (auto& [key, counter] : out) list.push_back(std::move(counter));
    return list;
}

size_t stocked(const Resolved& campaign, const ModCounter& counter) {
    const auto* d = at_counter(campaign, counter);
    return d ? size_t(std::count_if(d->cars.begin(), d->cars.end(), [&](const auto& o) { return has(counter.cars, o.car); })) : 0;
}

Draft::Edit mod_dealer_edit(const Draft& draft, const Resolved& campaign, const std::vector<ModCounter>& counters, bool sell) {
    Draft::Edit edit;
    for (const auto& counter : counters) {
        const auto* d = at_counter(campaign, counter);
        if (!d) {
            if (!sell) continue;
            const auto id = unique_id(draft, "dealers", counter.maker + "_" + counter.page);
            auto doc = gt3r::IniDocument::parse(dealer_reference(id, "none", counter.maker, counter.page));
            Dealer fresh;
            fresh.source = "none";
            set_stock(doc, fresh, counter.cars);
            edit["dealers/" + id + ".ini"] = doc.serialize();
            continue;
        }
        const auto now = labels(*d);
        auto cars = now;
        if (sell) {
            for (const auto& car : counter.cars)
                if (!has(cars, car)) cars.push_back(car);
        } else std::erase_if(cars, [&](const auto& car) { return has(counter.cars, car); });
        if (cars == now) continue;
        if (cars.empty() && (d->source.empty() || d->source == "none")) {
            edit[d->file] = std::nullopt;
            continue;
        }
        auto doc = draft.open(d->file);
        set_stock(doc, *d, cars);
        edit[d->file] = doc.serialize();
    }
    return edit;
}

db::KitGroups campaign_kits(const std::vector<Dealer>& dealers, const db::KitGroups& all) {
    const auto sold_at = [&](const std::string& car) {
        std::set<std::string> out;
        for (const auto& d : dealers)
            if (std::any_of(d.cars.begin(), d.cars.end(), [&](const auto& o) { return o.car == car; })) out.insert(d.key());
        return out;
    };
    db::KitGroups out;
    for (const auto& [base, kits] : all) {
        const auto counters = sold_at(base);
        if (counters.empty()) continue;
        std::vector<db::KitChoice> kept;
        for (const auto& k : kits)
            if (k.label == base || sold_at(k.label) == counters) kept.push_back(k);
        if (kept.size() > 1) out[base] = std::move(kept);
    }
    return out;
}

} // namespace gt4r::campaign
