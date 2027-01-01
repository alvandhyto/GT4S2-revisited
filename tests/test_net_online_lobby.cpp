// The app's online lobby on our lobby records (app/screen_online_lobby.cpp, docs/specs/net.md "The app's lobby"): two
// lobbies in one process over the loopback, each player's car in its record, ready at sequence 8, the host's Start wanting
// the race; a garage car of the saved game (menu::garage_choices) travels with its parts and condition.

#include "menu_run_flow.h"

#include "gt4r/menu/game.h"
#include "gt4r/menu/game_network.h"
#include "gt4r/menu/game_progress.h"
#include "gt4r/net/car_specs.h"
#include "gt4r/net/identity.h"
#include "gt4r/net/lobby.h"
#include "gt4r/net/version_check.h"
#include "gt4r/sim/ai/run.h"
#include "gt4r/sim/car_spec.h"
#include "gt4r/sim/program.h"
#include "net_ports.h"

#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <random>
#include <thread>

namespace {

struct Builder {
    db::SpecDb db;
    sim::Program program;
    net::CarBuilder builder;
    explicit Builder(Disc& d)
        : db(sim::ai::open_specdb(d)), program(sim::Program::load(d)), builder(db, program, [&d](const std::string& path) -> std::optional<Bytes> {
              const gt3r::Volume::Entry* e = d.volume().find(path);
              return e ? std::optional<Bytes>(d.volume().read(*e)) : std::nullopt;
          }) {}
    void give(net::Lobby& l) {
        l.digest_car = [this](const net::CarChoice& c) { return builder.digest(c); };
        l.check_car = [this](const net::CarChoice& c, const net::LobbyLimits& limits) { return net::limits_problem(builder, c, limits); };
        l.build_car = [this](const net::CarChoice& c, const std::string&) { return builder.raced(c, 0); };
    }
};

struct Machine {
    gt3r::net::Session session;
    net::Lobby lobby{session};
    Machine() { session.set_disc({"gt4", "another game"}); }
};

bool until(const std::function<void()>& frame, const std::function<bool()>& done) {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 4000 || std::chrono::steady_clock::now() - start < std::chrono::seconds(20); ++i) {
        if (done()) return true;
        frame();
        if (i % 4 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

// Our record as the lobby page sends it.
void announce(net::Lobby& l, net::CarChoice c, bool ready, const net::RaceRules* rules = nullptr, const std::string& course = {}) {
    c.digest = l.digest_car(c);
    l.change([&](net::Member& m) {
        m.choice = c, m.sequence = ready ? 8 : 2;
        if (rules) m.rules = *rules, m.course = course;
    });
}

} // namespace

TEST(disc_net_online_lobby_garage_car) {
    Disc* disc = gt4_disc();
    if (!disc) SKIP("set GT4R_DISC to a Gran Turismo 4 disc");
    if (disc->info().game != Game::GT4) SKIP("Prologue has no online races");
    Builder cars(*disc);
    if (!cars.program.known()) SKIP("the disc's program is not known");
    // A saved game with garage cars, and its cars as the lobby takes them.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("gt4r-net-test-lobby-" + std::to_string(std::random_device{}()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    std::vector<menu::GarageChoice> garage;
    {
        Flow f(*disc, "US", dir.string());
        menu::ProgressPlan plan = menu::default_progress_plan(*f.rt);
        plan.licenses.clear();
        CHECK(menu::play_progress(*f.rt, plan).ok);
        garage = menu::garage_choices(*f.rt);
        CHECK(f.clean());
    }
    CHECK(!garage.empty());
    if (garage.empty()) return;
    const net::CarChoice mine = garage.front().choice;
    CHECK(mine.garage && !mine.label.empty());
    std::printf("  the garage's first car: %s, paint %d\n", mine.label.c_str(), mine.paint);

    gt3r::net::Session::set_advertise_lan(false);
    Machine one, two;
    cars.give(one.lobby), cars.give(two.lobby);
    std::string error;
    CHECK(test::on_free_port([&](u16 at) { return one.session.host(at, "One", "", 0, &error); }));
    one.lobby.begin("One");
    CHECK(two.session.join("127.0.0.1:" + std::to_string(one.session.port()), "Two", "", 0, &error));
    two.lobby.begin("Two");
    const auto frame = [&] { one.lobby.poll(), two.lobby.poll(); };
    CHECK(until(frame, [&] { return one.lobby.active() && two.lobby.active() && one.lobby.count() == 2; }));
    net::RaceRules rules;
    rules.laps = 1;
    net::CarChoice theirs;
    theirs.label = cars.db.cars().front().label;
    one.lobby.enter_sync(), two.lobby.enter_sync();
    announce(one.lobby, mine, false, &rules, "tsukuba");
    announce(two.lobby, theirs, false);
    // Not ready: the host waits for the guest.
    CHECK(until(frame, [&] { return two.lobby.host_member().course == "tsukuba" && one.lobby.member(1).choice.has_value(); }));
    CHECK(!one.lobby.waiting_for().empty());
    // Ready, then the host's Start.
    announce(two.lobby, theirs, true);
    announce(one.lobby, mine, true, &rules, "tsukuba");
    one.lobby.want_race("tsukuba");
    std::optional<net::OnlineRace> oa, ob;
    CHECK(until(frame, [&] {
        if (!oa) oa = one.lobby.take_race();
        if (!ob) ob = two.lobby.take_race();
        return oa && ob;
    }));
    if (oa && ob && oa->cars.size() == 2 && ob->cars.size() == 2) {
        CHECK(oa->course == "tsukuba" && ob->course == "tsukuba" && ob->rules.laps == 1);
        CHECK(ob->cars[0].label == mine.label && ob->cars[0].condition && *ob->cars[0].condition == mine.condition && ob->cars[0].digest);
        CHECK(ob->cars[0].equipment && oa->cars[0].equipment && ob->cars[0].equipment->bytes == oa->cars[0].equipment->bytes);
        CHECK(ob->cars[1].label == theirs.label && !ob->cars[1].condition);
    }
    // Its power as GT mode's garage shows it: the engine's and the oil's condition counted (condition +0x04, +0x08, +0x14).
    {
        const auto power = [&](float engine, float oil, bool no_wear) {
            net::CarChoice car = mine;
            std::memcpy(&car.condition[0x04], &engine, 4), std::memcpy(&car.condition[0x08], &oil, 4);
            car.condition[0x14] = no_wear;
            return cars.builder.power_ps(car);
        };
        const float as_built = power(0, 0, true), fresh_oil = power(0, -1e9f, false), worn = power(1e9f, 0, false), old_oil = power(0, 1e9f, false);
        CHECK(as_built > 0 && fresh_oil > as_built && worn < as_built && old_oil < as_built);
    }
    // The limits: a garage car is not a car as sold.
    net::CarChoice c = mine;
    c.digest = cars.builder.digest(c);
    net::LobbyLimits limits;
    CHECK(net::limits_problem(cars.builder, c, limits).empty());
    limits.garage_cars = false;
    CHECK(!net::limits_problem(cars.builder, c, limits).empty());
    std::filesystem::remove_all(dir);
}

// The host's tire rule (net::LobbyLimits::tires): an arcade car's kinds as raced, the kinds it can be put on, and the rule
// refusing a car whose front or rear tires it does not allow.
TEST(disc_net_online_lobby_tire_rule) {
    Disc* disc = gt4_disc();
    if (!disc) SKIP("set GT4R_DISC to a Gran Turismo 4 disc");
    if (disc->info().game != Game::GT4) SKIP("Prologue has no online races");
    Builder cars(*disc);
    if (!cars.program.known()) SKIP("the disc's program is not known");
    int tried = 0, changed = 0;
    for (const db::CarEntry& e : cars.db.cars()) {
        net::CarChoice c;
        c.label = e.label;
        c.digest = cars.builder.digest(c);
        if (!c.digest) continue;
        if (++tried > 40) break;
        const std::array<int, 2> own = cars.builder.tires(c);
        CHECK(own[0] >= 0 && own[0] < net::kTireKinds && own[1] >= 0 && own[1] < net::kTireKinds);
        const std::vector<int> choices = cars.builder.tire_choices(c);
        CHECK(std::find(choices.begin(), choices.end(), own[0]) != choices.end());
        CHECK(std::is_sorted(choices.begin(), choices.end()));
        net::LobbyLimits limits;
        CHECK(net::limits_problem(cars.builder, c, limits).empty());
        // Only the car's own front kind (and rear kind) allowed: still races; neither: refused.
        limits.tires = u16((1u << own[0]) | (1u << own[1]));
        CHECK(net::limits_problem(cars.builder, c, limits).empty());
        limits.tires = u16(net::kAllTires & ~(1u << own[0]));
        CHECK(net::limits_problem(cars.builder, c, limits) == "the host does not allow its tires");
        // Another kind the car has on both axles: chosen, it is what the car races on and what the rule judges.
        for (int k : choices) {
            if (k == own[0] || k == own[1]) continue;
            net::CarChoice d = c;
            d.tire = k;
            d.digest = cars.builder.digest(d);
            const std::array<int, 2> t = cars.builder.tires(d);
            if (t[0] != k || t[1] != k) continue;
            ++changed;
            limits.tires = u16(1u << k);
            CHECK(net::limits_problem(cars.builder, d, limits).empty());
            CHECK(!net::limits_problem(cars.builder, c, limits).empty());
            break;
        }
        // A garage car races on its own: its kinds alone.
        net::CarChoice g = c;
        g.garage = true;
        CHECK(sim::stock_car(cars.db, cars.program, c.label, g.equipment));
        std::vector<int> mine = {own[0]};
        if (own[1] != own[0]) mine.push_back(own[1]);
        std::sort(mine.begin(), mine.end());
        CHECK(cars.builder.tire_choices(g) == mine);
    }
    std::printf("  %d cars, %d on another kind of tires\n", tried, changed);
    CHECK(tried > 0 && changed > 0);
}

// Not a test of its own: a host without a game for one copy of it to join on this machine (`GT4R_HOST_FOR_GAME=<port>`, the
// first disc of GT4R_DISC the host's), its car and a CPU car ones that only LM Restoration changes. The copy, on a disc with the
// other make of them: `GT4R_NET_LOOPBACK=1 GT4R_ONLINE="join=127.0.0.1,port=<port>,car=s2000_lm_race_00,name=Two" gt4r <disc> --screen online`.
TEST(disc_net_host_for_a_game) {
    const char* at = std::getenv("GT4R_HOST_FOR_GAME");
    if (!at || !*at) SKIP("for a run beside the game: GT4R_HOST_FOR_GAME=<port>");
    Disc* disc = test::spec_ii_disc();
    if (!disc) SKIP("set GT4R_DISC to a Spec II disc");
    Builder cars(*disc);
    const DiscInfo& info = disc->info();
    gt3r::net::Session::set_advertise_lan(false);
    Machine host;
    const std::optional<gt3r::net::OnlineDisc> id = net::online_disc(info);
    CHECK(id);
    if (!id) return;
    host.session.set_disc(*id);
    net::name_the_game(host.session);
    cars.give(host.lobby);
    host.lobby.our_disc = info.psp_cars && info.lm_restoration ? net::SpecIIDisc::PspLm
                          : info.psp_cars                      ? net::SpecIIDisc::PspCars
                          : info.lm_restoration                ? net::SpecIIDisc::LmRestoration
                                                               : net::SpecIIDisc::Plain;
    host.lobby.own_specs = [&] { return std::optional<Bytes>(net::collect_car_specs(cars.db).serialize()); };
    std::string error;
    CHECK(host.session.host(u16(std::atoi(at)), "One", "", 0, &error));
    host.lobby.begin("One");
    net::CarChoice mine, cpu;
    mine.label = "rx8_lm_01", cpu.label = "fto_lm_race_00";
    mine.digest = cars.builder.digest(mine), cpu.digest = cars.builder.digest(cpu);
    host.lobby.set_cpu_cars({cpu});
    net::RaceRules rules;
    rules.laps = 1;
    host.lobby.enter_sync();
    announce(host.lobby, mine, true, &rules, "tsukuba");
    const auto wait = [&](int seconds, const std::function<bool()>& done) {
        for (int i = 0; i < seconds * 200 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return done();
    };
    std::optional<net::OnlineRace> race;
    std::string waited;
    CHECK(wait(120, [&] {
        host.lobby.poll();
        if (host.lobby.count() >= 2) {
            if (const std::string why = host.lobby.waiting_for(); why != waited) std::printf("  waiting for: %s\n", (waited = why).c_str());
            host.lobby.want_race("tsukuba");
        }
        if (!race) race = host.lobby.take_race();
        return race.has_value();
    }));
    if (!race) return;
    CHECK(race->cars.size() == 3);
    for (const net::RaceCar& c : race->cars) {
        net::CarChoice sold;
        sold.label = c.label;
        std::printf("  %s: %s, %s\n", c.player.c_str(), c.label.c_str(), c.digest == cars.builder.digest(sold) ? "the host's make" : "another make");
        CHECK(net::lm_only_car(c.label) && c.digest == cars.builder.digest(sold));
    }
    host.session.loaded();
    bool gone = false;
    (void)wait(90, [&] {
        host.session.poll();
        while (host.session.next_event()) {}
        if (!gone && host.session.all_loaded()) host.session.go(1500), gone = true, std::printf("  every machine has loaded the race\n");
        return !host.session.active() || host.session.players().size() < 2;
    });
    CHECK(gone);
}
