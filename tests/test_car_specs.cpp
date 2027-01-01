// The host's specifications of the cars only LM Restoration changes (net/car_specs.h). With a Spec II disc with that patch and
// one without in GT4R_DISC: each builds the other's make of them, as that disc does, and every other car as before.

#include "test_framework.h"

#include "gt4r/net/car_choice.h"
#include "gt4r/net/car_specs.h"
#include "gt4r/net/psp_cars.h"
#include "gt4r/sim/program.h"

#include <algorithm>

using namespace gt4r;

namespace {

sim::FileReader reader(Disc& disc) {
    gt3r::Volume* vol = &disc.volume();
    return [vol](const std::string& path) -> std::optional<Bytes> {
        const gt3r::Volume::Entry* e = vol->find(path);
        return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
    };
}

// A disc's cars, by its own rows or by `rows`.
struct Side {
    sim::Program program;
    db::SpecDb db;
    net::CarBuilder builder;
    explicit Side(Disc& disc, std::shared_ptr<const db::RowOverrides> rows = nullptr)
        : program(sim::Program::load(disc)), db(reader(disc), [vol = &disc.volume()](const std::string& dir) { return vol->list_dir(dir); }, "american"),
          builder((db.set_rows(std::move(rows)), db), program, reader(disc)) {} // (the rows before anything is read)
};

} // namespace

TEST(car_specs_format) {
    net::CarSpecs s;
    s.rows = {{"GEAR", "ge_rx8_lm_01_a", Bytes(45, 3)}, {"CHASSIS", "ch_rx8_lm_01_a", Bytes(37, 1)}};
    const Bytes b = s.serialize();
    const std::optional<net::CarSpecs> back = net::CarSpecs::parse(b);
    CHECK(back && back->rows.size() == 2 && back->rows[1].label == "ch_rx8_lm_01_a" && back->rows[0].bytes == s.rows[0].bytes);
    for (size_t n = 0; n < b.size(); ++n) CHECK(!net::CarSpecs::parse(ByteSpan(b.data(), n)));
    Bytes longer = b;
    longer.push_back(0);
    CHECK(!net::CarSpecs::parse(longer));
    CHECK(net::lm_only_car("rx8_lm_01") && !net::lm_only_car("slr_mclaren_03") && !net::lm_only_car("rx8_02"));
    db::Table t = db::Table::make(0, 2, {4, 9}, {1, 2, 3, 4});
    t.set_row(9, Bytes{7, 8}), t.set_row(5, Bytes{7, 8}), t.set_row(4, Bytes{7});
    CHECK(t.row(4)[0] == 1 && t.row(9)[0] == 7 && t.row(9)[1] == 8 && t.size() == 2);
}

TEST(car_specs_of_the_other_disc) {
    // (one pair each way for every Spec II disc beside the first of the other make)
    std::vector<Disc*> plain, lm;
    for (const auto& d : test::discs())
        if (test::spec_ii(*d)) (d->info().lm_restoration ? lm : plain).push_back(d.get());
    if (plain.empty() || lm.empty()) SKIP("no Spec II discs with and without LM Restoration");
    std::vector<std::pair<Disc*, Disc*>> pairs;
    for (Disc* d : plain) pairs.push_back({d, lm[0]}), pairs.push_back({lm[0], d});
    for (size_t i = 1; i < lm.size(); ++i) pairs.push_back({plain[0], lm[i]}), pairs.push_back({lm[i], plain[0]});
    for (const auto& [host_disc, guest_disc] : pairs) {
        Side host(*host_disc), own(*guest_disc);
        const Bytes sent = net::collect_car_specs(host.db).serialize();
        std::string why;
        const std::optional<net::CarSpecs> came = net::CarSpecs::parse(sent, &why);
        CHECK(came);
        if (!came) return;
        std::optional<db::RowOverrides> rows = net::fit_car_specs(*came, own.db, &why);
        if (!rows) std::printf("  %s\n", why.c_str());
        CHECK(rows);
        if (!rows) return;
        Side guest(*guest_disc, std::make_shared<const db::RowOverrides>(std::move(*rows)));
        int differ = 0, alike = 0, others = 0;
        for (const auto& [label, id] : own.db.labels("GENERIC_CAR")->entries) {
            net::CarChoice c;
            c.label = label;
            const u64 before = own.builder.digest(c), now = guest.builder.digest(c);
            if (!net::lm_only_car(label)) {
                others += before != now;
                continue;
            }
            const u64 theirs = host.builder.digest(c);
            differ += before != theirs, alike += now == theirs;
            CHECK(guest.builder.power_ps(c) == host.builder.power_ps(c));
            // The same car out of the guest's garage: as sold there, and with its settings at an end of their range.
            const std::optional<sim::Equipment> stock = own.builder.stock(label);
            CHECK(stock);
            if (!stock) continue;
            for (const bool tuned : {false, true}) {
                net::CarChoice g = c;
                g.garage = true, g.equipment = *stock;
                if (tuned) {
                    const ByteSpan body = db::part_row(own.db, stock->part(sim::Equipment::RacingModify));
                    g.equipment.set_b(sim::Equipment::DownforceFront, body[0x0D]), g.equipment.set_b(sim::Equipment::DownforceRear, body[0x10]);
                    g.equipment.set_h(sim::Equipment::FinalDrive, u16(g.equipment.h(sim::Equipment::FinalDrive) + 100));
                }
                guest.builder.adopt(g, *stock);
                g.digest = guest.builder.digest(g);
                const std::string there = host.builder.problem(g), here = guest.builder.problem(g);
                if (!there.empty() || !here.empty()) std::printf("  %s%s: %s / %s\n", label.c_str(), tuned ? " tuned" : "", there.c_str(), here.c_str());
                CHECK(there.empty() && here.empty());
                if (!tuned) CHECK(g.equipment.bytes == host.builder.stock(label)->bytes);
            }
        }
        std::printf("  %zu bytes sent; %d of 11 differ, %d taken, %d others changed\n", sent.size(), differ, alike, others);
        CHECK(differ == 11 && alike == 11 && others == 0);
        // What another player may not send: another car's row, one of another size, a part this disc lacks.
        net::CarSpecs bad = *came;
        bad.rows[0].label = "ch_rx8_02_a";
        CHECK(!net::fit_car_specs(bad, own.db));
        bad = *came, bad.rows[0].bytes.pop_back();
        CHECK(!net::fit_car_specs(bad, own.db));
        bad = *came;
        for (net::CarSpecs::Row& r : bad.rows)
            if (r.table == "DEFAULT_PARTS") std::fill_n(r.bytes.begin(), 3, u8(0xEE));
        CHECK(!net::fit_car_specs(bad, own.db));
    }
}
