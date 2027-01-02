// The lobby's part for the cars only LM Restoration changes (docs/specs/net.md "Discs"): the host's disc's rows of them go to the
// players whose disc has another make, whose car database then holds the host's until they leave the lobby.

#include "gt4r/app/online.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/net/car_specs.h"
#include "gt4r/net/mod_car_package.h"
#include "gt4r/net/psp_cars.h"

#include "base/log.h"

#include <algorithm>
#include <map>

namespace gt4r {

namespace {

// Those cars as sold by this disc's own rows, and the mods' cars made from them, while the host's are in use.
std::map<std::string, sim::Equipment>& own_stock() {
    static std::map<std::string, sim::Equipment> s;
    return s;
}

} // namespace

void online_car_specs(App& app, net::Lobby& l) {
    if (l.use_specs) return; // (set once: they read the database each time, which the host's rows replace)
    App* a = &app;
    l.prepare = [a] { online_setup(*a); };
    l.own_specs = [a]() -> std::optional<Bytes> {
        db::SpecDb* sdb = a->db();
        if (!sdb) return std::nullopt;
        const net::CarSpecs specs = net::collect_car_specs(*sdb);
        if (specs.rows.empty()) return std::nullopt;
        return specs.serialize();
    };
    l.use_specs = [a](ByteSpan blob) -> std::string {
        const std::shared_ptr<db::SpecDb> sdb = a->shared_db();
        const net::CarBuilder* own = online_builder();
        if (!sdb || !own) return "no car database";
        std::string why;
        const std::optional<net::CarSpecs> specs = net::CarSpecs::parse(blob, &why);
        std::optional<db::RowOverrides> rows = specs ? net::fit_car_specs(*specs, *sdb, &why) : std::nullopt;
        if (!rows) return why;
        std::map<std::string, sim::Equipment> stock;
        const auto keep = [&](const std::string& label) {
            if (const std::optional<sim::Equipment> eq = own->stock(label)) stock[label] = *eq;
        };
        if (const db::Labels* cars = sdb->labels("GENERIC_CAR"))
            for (const auto& [label, id] : cars->entries)
                if (net::lm_only_car(label)) keep(label);
        for (const std::string& label : sdb->mod_cars().labels())
            if (const db::ModCarDef* def = sdb->mod_cars().def(label)) {
                const net::CarBases bases = net::car_bases(*def);
                if (std::any_of(bases.cars.begin(), bases.cars.end(), [](const std::string& c) { return net::lm_only_car(c); })) keep(label);
            }
        own_stock() = std::move(stock);
        a->use_host_rows(std::make_shared<const db::RowOverrides>(std::move(*rows)));
        online_setup(*a); // (the builder of the database read again)
        return {};
    };
    l.drop_specs = [a] {
        own_stock().clear();
        a->use_host_rows(nullptr); // (the builder follows with the next lobby: Lobby::prepare)
    };
}

void online_host_car(net::CarChoice& c) {
    const net::CarBuilder* b = online_builder();
    if (const auto was = own_stock().find(c.label); c.garage && b && was != own_stock().end()) b->adopt(c, was->second);
}

} // namespace gt4r
