// The mod store (docs/specs/mod-store.md): the site's answers read, versions told apart, what was installed from where, and whole
// installs from a server of the test's own on this machine.

#include "test_framework.h"

#include "base/sha256.h"
#include "gt4r/app/new_pad.h"
#include "gt4r/save/host_files.h"
#include "gt4r/store/match.h"
#include "gt4r/store/store.h"
#include "vfs/mod_archive.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <thread>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace gt4r;
using store::Mod;

#define CHECK_THROWS(e)          \
    do {                         \
        bool threw = false;      \
        try {                    \
            (void)(e);           \
        } catch (const std::exception&) { \
            threw = true;        \
        }                        \
        CHECK(threw);            \
    } while (0)

namespace {

const std::string kSum(64, 'a');

std::string entry(const std::string& more) {
    return R"({"id":7,"slug":"bmw-m3","name":"BMW M3","game":"gt4r","category":"cars","make_label":"BMW","version":"1.1","size_bytes":1234567,"downloads":41,"sha256":")" + kSum + "\"" + more + "}";
}

} // namespace

TEST(store_list_reads_the_sites_answer) {
    const std::string json = R"({"mods":[)" + entry(R"(,"author":"maker","pictures":3,"updated":"2026-12-20T10:30:00Z")") + "]}";
    const std::vector<Mod> mods = store::parse_store(json);
    CHECK(mods.size() == 1);
    CHECK(mods[0].id == 7 && mods[0].slug == "bmw-m3" && mods[0].name == "BMW M3" && mods[0].make == "BMW" && mods[0].version == "1.1");
    CHECK(mods[0].author == "maker" && mods[0].pictures == 3 && mods[0].updated == "2026-12-20" && mods[0].size == 1234567 && mods[0].downloads == 41);
    CHECK(mods[0].type == store::Type::Cars);
    // (kept for the next start: read back the same)
    const std::vector<Mod> again = store::parse_store(store::write_store(mods));
    CHECK(again.size() == 1 && again[0].slug == "bmw-m3" && again[0].sha256 == kSum && again[0].author == "maker" && again[0].type == store::Type::Cars && again[0].pictures == 3);
    // The folders of a mod, when the site says them.
    const std::string with = R"({"mods":[)" + entry(R"(,"folders":[{"id":"m3","name":"M3","version":"1.0","print":"ab","cars":["z","a"]},{"id":"w"}])") + "]}";
    for (const std::vector<Mod>& m : {store::parse_store(with), store::parse_store(store::write_store(store::parse_store(with)))})
        CHECK(m.at(0).folders.size() == 2 && m[0].folders[0].id == "m3" && m[0].folders[0].print == "ab" && m[0].folders[0].cars == (std::vector<std::string>{"a", "z"}) && m[0].folders[1].cars.empty());
    // The route of a site without the store's own.
    const std::vector<Mod> page = store::parse_mods_page("[" + entry("") + "]");
    CHECK(page.size() == 1 && page[0].author.empty() && page[0].pictures == -1);
}

TEST(store_list_leaves_out_what_it_cannot_offer) {
    const auto count = [](const std::string& e) { return store::parse_mods_page("[" + e + "]").size(); };
    const auto with = [](std::string from, const std::string& to) {
        std::string e = entry("");
        const size_t at = e.find(from);
        return e.replace(at, from.size(), to);
    };
    CHECK(count(entry("")) == 1);
    CHECK(count(with(R"("game":"gt4r")", R"("game":"gt3r")")) == 0); // (Gran Turismo 3's are not for this game)
    CHECK(count(with("bmw-m3", "../../etc")) == 0);
    CHECK(count(with("bmw-m3", "a/b")) == 0);
    CHECK(count(with("\"id\":7", "\"id\":-7")) == 0);
    CHECK(count(with("\"id\":7", "\"id\":\"7\"")) == 0);
    CHECK(count(with("1234567", "0")) == 0);
    CHECK(count(with(kSum, "abc")) == 0);
    CHECK(count(with("BMW M3", "")) == 0);
    CHECK(count("null") == 0);
    CHECK(count("{}") == 0);
    CHECK_THROWS(store::parse_store("<html>"));
    CHECK_THROWS(store::parse_store("{}"));
    CHECK_THROWS(store::parse_mods_page(R"({"error":"no"})"));
    CHECK_THROWS(store::parse_details(R"({"error":"no"})"));
}

TEST(store_types_and_details) {
    const auto type = [](const std::string& category, const std::string& collection) {
        std::string e = entry(",\"collection\":\"" + collection + "\"");
        e.replace(e.find("\"cars\""), 6, "\"" + category + "\"");
        return store::parse_mods_page("[" + e + "]").at(0).type;
    };
    CHECK(type("tracks", "") == store::Type::Courses);
    CHECK(type("textures", "") == store::Type::Textures);
    CHECK(type("audio", "") == store::Type::Sounds);
    CHECK(type("utilities", "") == store::Type::Extras);
    CHECK(type("something-new", "") == store::Type::Extras);
    CHECK(type("cars", "gt4-rebadged") == store::Type::Rebadged);

    const store::Details d = store::parse_details(
        R"({"game":"gt4r","username":"maker","description":"One\r\n\r\n\r\nTwo \u2013 \u201chi\u201d \ud83d\ude80","versions":[{"id":9,"changelog":"New","license":"CC BY 4.0","pictures":4},{"id":8}]})");
    CHECK(d.id == 9 && d.author == "maker" && d.pictures == 4 && d.changes == "New" && d.license == "CC BY 4.0");
    CHECK(d.description == "One\n\nTwo - \"hi\"");
}

TEST(store_versions_compared) {
    const auto newer = [](const char* a, const char* b) { return store::newer_version(a, b) && !store::newer_version(b, a); };
    const auto same = [](const char* a, const char* b) { return !store::newer_version(a, b) && !store::newer_version(b, a); };
    CHECK(newer("1.1", "1.0"));
    CHECK(newer("1.10", "1.9"));
    CHECK(newer("2", "1.9.9"));
    CHECK(newer("1.0.1", "1.0"));
    CHECK(newer("v1.1", "1.0"));
    CHECK(newer("1.1967", "1.2"));
    CHECK(same("1.0.0", "1.0"));
    CHECK(same("V1.0", "1"));
    CHECK(same("", ""));
    CHECK(newer("1.0", "1.0-rc1"));
    CHECK(newer("1.0-rc10", "1.0-rc9"));
    CHECK(newer("1.0", "1.0b"));
    CHECK(newer("1.0", "1.0 beta"));
    CHECK(newer("1.0c", "1.0"));
    CHECK(newer("1.0", ""));
    CHECK(newer("99999999999999999999999.1", "3"));
}

TEST(store_ratings_read) {
    const auto read = [](const std::string& more) { return store::parse_store("{\"mods\":[" + entry(more) + "]}").at(0); };
    CHECK(read("").votes == -1); // (a site without ratings, and the list kept by an older game)
    const Mod rated = read(R"(,"votes":12,"rating":4.5,"rating_score":4.17)"), none = read(R"(,"votes":0)");
    CHECK(rated.votes == 12 && rated.rating == 4.5f && rated.score == 4.17);
    CHECK(none.votes == 0 && none.rating == 0 && none.score == 0);
    CHECK(read(R"(,"votes":3,"rating":99)").votes == 0);
    CHECK(read(R"(,"votes":"many","rating":4)").votes == -1);
    for (const Mod& m : {rated, none, read("")}) {
        const Mod again = store::parse_store(store::write_store({m})).at(0);
        CHECK(again.votes == m.votes && again.rating == m.rating && again.score == m.score);
    }
    CHECK(store::stars_text(4.5f) == "4.5" && store::stars_text(4) == "4" && store::votes_text(1) == "1 vote" && store::votes_text(1200) == "1,200 votes");
}

TEST(store_votes_kept_and_keys) {
    store::Votes v;
    v.secret = store::new_secret(), v.given = {{"bmw-m3", 4}, {"route-11", 1}};
    CHECK(store::good_sha256(v.secret) && v.secret != store::new_secret());
    const store::Votes again = store::read_votes(store::write_votes(v));
    CHECK(again.secret == v.secret && again.given == v.given);
    CHECK(store::read_votes("").secret.empty() && store::read_votes("{}").secret.empty() && store::read_votes(R"({"secret":"x"})").secret.empty());
    // A key for each mod, always the same one, which does not show the secret.
    const std::string a = store::voter_key(v.secret, "bmw-m3");
    CHECK(store::good_sha256(a) && a == store::voter_key(v.secret, "bmw-m3") && a != store::voter_key(v.secret, "route-11") && a != store::voter_key(store::new_secret(), "bmw-m3") && a != v.secret);
}

TEST(store_search_and_sort) {
    std::vector<Mod> mods(4);
    for (Mod& m : mods) m.type = store::Type::Cars;
    mods[0].name = "Citroën 2CV", mods[0].make = "Citroen", mods[0].downloads = 5, mods[0].id = 1, mods[0].size = 9;
    mods[1].name = "BMW M3 GTR", mods[1].author = "Alice", mods[1].downloads = 50, mods[1].id = 2, mods[1].size = 3;
    mods[2].name = "Route 11", mods[2].type = store::Type::Courses, mods[2].id = 3;
    mods[3].name = "alfa GTA", mods[3].downloads = 5, mods[3].id = 4, mods[3].size = 5;
    using V = std::vector<int>;
    using store::Sort;
    CHECK(store::choose(mods, store::Type::Cars, Sort::Downloads, "") == (V{1, 3, 0}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Newest, "") == (V{3, 1, 0}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "") == (V{3, 1, 0}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Size, "") == (V{0, 3, 1}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Oldest, "") == (V{0, 1, 3}));
    mods[0].score = 3.75, mods[1].score = 0, mods[3].score = 4.2;
    CHECK(store::choose(mods, store::Type::Cars, Sort::Rated, "") == (V{3, 0, 1}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "citroen") == (V{0}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "  gtr  bmw ") == (V{1}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "ALICE") == (V{1}));
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "route") == (V{2})); // (every type)
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "zzz").empty());
    CHECK(store::choose(mods, store::Type::Cars, Sort::Name, "   ") == (V{3, 1, 0}));
}

TEST(store_cards_stay_in_the_list) {
    using store::Shelf;
    const auto moved = [](Shelf at, int by, int count) { return store::shelf_moved(at, by, count, 3, 3); };
    // A page up from the first line stays there (it once left the first line at -3, and the cards were read before the list).
    CHECK(moved({0, 0}, -9, 100) == (Shelf{0, 0}));
    CHECK(moved({2, 0}, -9, 100) == (Shelf{2, 0}));
    CHECK(moved({0, -3}, -9, 100) == (Shelf{0, 0}));
    CHECK(moved({4, 0}, 9, 100) == (Shelf{13, 3}));
    CHECK(moved({99, 31}, 9, 100) == (Shelf{99, 31}));
    CHECK(moved({0, 0}, 9, 2) == (Shelf{1, 0}));
    CHECK(moved({-1, 0}, -9, 0) == (Shelf{-1, 0}));
    CHECK(moved({6, 0}, 3, 100) == (Shelf{9, 1}));
    CHECK(moved({5, 0}, 3, 7) == (Shelf{6, 0}));
    CHECK(moved({6, 0}, 3, 7) == (Shelf{6, 0}));
    for (int count = 0; count < 40; ++count)
        for (int cursor = 0; cursor < count; ++cursor)
            for (int first = 0; first < 14; ++first)
                for (const int by : {-9, -3, -1, 1, 3, 9}) {
                    const Shelf s = moved({cursor, first}, by, count);
                    CHECK(s.cursor >= 0 && s.cursor < count && s.first >= 0 && s.first * 3 <= s.cursor && s.cursor < (s.first + 3) * 3);
                }
}

TEST(menus_wait_for_a_new_pad_to_rest) {
    NewPad guard;
    gt3r::PadState rest, held;
    held.buttons = 1;
    CHECK(guard.filter(held, 0.1).buttons == 1); // (no pad is new)
    guard.connected();
    CHECK(guard.filter(held, 0.5).buttons == 0);
    CHECK(guard.filter(held, 0.7).buttons == 0); // still held
    CHECK(guard.filter(rest, 0.1).buttons == 0);
    CHECK(guard.filter(held, 0.1).buttons == 1);
    guard.connected();
    CHECK(guard.filter(held, 2.9).buttons == 0);
    CHECK(guard.filter(held, 0.2).buttons == 1); // (not for ever)
}

TEST(store_texts) {
    CHECK(store::size_text(982'000'000) == "982 MB");
    CHECK(store::size_text(1'800'000'000) == "1.80 GB");
    CHECK(store::size_text(5'440'000) == "5.4 MB");
    CHECK(store::size_text(400) == "1 KB");
    CHECK(store::count_text(1104) == "1,104" && store::count_text(12) == "12" && store::count_text(1234567) == "1,234,567");
    CHECK(store::plain_text("a\tb\x01  c \xff") == "a b c");
    CHECK(store::plain_text("\xe2\x80\x99s \xc3\xa9") == "'s \xc3\xa9");
    CHECK(!http::allowed("http://gtmods.site/a") && !http::allowed("file:///etc/passwd") && !http::allowed("http://127.0.0.1:80@evil.example/"));
    CHECK(!http::allowed("https://a b") && !http::allowed("https://user@host/"));
    CHECK(http::allowed("https://gtmods.site/a?b=1") && http::allowed("http://127.0.0.1:8080/a"));
}

TEST(store_pictures_damaged_or_too_large) {
    CHECK_THROWS(store::open_picture(ByteSpan{}, 240));
    const std::string page = "<html>not found</html>";
    CHECK_THROWS(store::open_picture(ByteSpan(reinterpret_cast<const u8*>(page.data()), page.size()), 240));
    const u8 huge[] = {0xFF, 0xD8, 0xFF, 0xC0, 0, 17, 8, 0x7F, 0xFF, 0x7F, 0xFF, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
    CHECK(store::jpeg_size(huge)->width == 0x7FFF);
    CHECK_THROWS(store::open_picture(huge, 240));
    const u8 cut[] = {0xFF, 0xD8, 0xFF, 0xC0, 0, 17, 8, 0, 16, 0, 16, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1, 0xFF, 0xDA};
    CHECK_THROWS(store::open_picture(cut, 240));
    std::vector<u32> four(400 * 200, 0xFF102030u);
    int w = 400, h = 200;
    store::shrink(four, w, h, 100);
    CHECK(w == 100 && h == 50 && four.size() == 5000 && four[4999] == 0xFF102030u);
    store::shrink(four, w, h, 300);
    CHECK(w == 100); // (never larger)
}

TEST(store_records_tell_what_came_from_where) {
    const store::Record r{12, "bmw-m3", "BMW \"M3\"", "1.0", kSum, "1.0.0"};
    const std::optional<store::Record> back = store::read_record(store::write_record(r));
    CHECK(back && back->id == 12 && back->slug == "bmw-m3" && back->name == r.name && back->version == "1.0" && back->sha256 == kSum && back->own_version == "1.0.0");
    CHECK(!store::read_record("") && !store::read_record("{}") && !store::read_record("[1]"));

    std::vector<store::Folder> folders(5);
    folders[0] = {"m3", "BMW M3 mod", "1.0.0", "x", r};
    folders[1] = {"m3-b", "BMW M3 b", "1.0.0", "x", r};
    folders[2] = {"changed", "Changed by hand", "2.0", "x", store::Record{3, "changed", "Changed", "1.0", kSum, "1.0"}};
    folders[3] = {"hand", "By hand", "1.0", "y", std::nullopt};
    folders[4] = {"other", "Other", "", "", store::Record{4, "other", "Other mod", "3", kSum, ""}};
    const std::vector<store::Installed> in = store::installed_mods(folders);
    CHECK(in.size() == 4);
    CHECK(in[0].record && in[0].folders.size() == 2 && in[0].version == "1.0" && in[0].name == r.name);
    CHECK(!in[1].record && in[1].version == "2.0" && in[1].name == "Changed by hand"); // (no version of the site's is guessed for it)
    CHECK(!in[2].record);
    CHECK(in[3].record && in[3].version == "3");

    Mod site;
    site.slug = "bmw-m3", site.id = 13, site.version = "1.1", site.sha256 = std::string(64, 'b');
    CHECK(store::is_update(site, r));
    site.version = "1.0";
    CHECK(store::is_update(site, r)); // (another file under the same name: uploaded later)
    site.version = "0.9";
    CHECK(!store::is_update(site, r));
    site.version = "1.1", site.sha256 = kSum;
    CHECK(!store::is_update(site, r)); // (the same file)
    site.sha256 = std::string(64, 'b'), site.id = 12;
    CHECK(!store::is_update(site, r));
    site.id = 13, site.slug = "bmw-m3-e30";
    CHECK(!store::is_update(site, r));
}

// ---- Mods installed by hand, compared with the site's list

namespace {

Mod with_folders(int id, const std::string& slug, const std::string& version, std::vector<store::ModFolder> folders) {
    Mod m;
    m.id = id, m.slug = slug, m.name = "Mod " + slug, m.version = version, m.sha256 = std::string(64, char('a' + id % 6)), m.folders = std::move(folders);
    return m;
}

} // namespace

TEST(store_match_print) {
    // The same folder and print as the site's test (GT Mod Manager, modfolders_test.go).
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gt4r-store-print";
    std::filesystem::remove_all(dir);
    for (const char* sub : {"cars", "models"}) std::filesystem::create_directories(dir / sub);
    const auto write = [&](const char* name, const char* text) { CHECK(host::write_text((dir / name).string(), text)); };
    write("mod.ini", "[mod]\nname = My car\nversion = 1.0 ; first\n");
    write("cars/a.ini", "[car]\nlabel = My_Car ; its name\n"), write("models/b.glb", "BB"), write(".gtmods-store.json", "{}");
    store::LocalFolder f{"my_car", dir.string(), "", "", "", {}};
    store::look(f);
    CHECK(f.name == "My car" && f.version == "1.0" && f.cars == std::vector<std::string>{"my_car"});
    CHECK(f.print == "2f73b0a09216338fcff634029f64ffb6");
    write("mod.ini", "[mod]\nversion = 2\npriority = 4\n");
    store::look(f);
    CHECK(f.print == "2f73b0a09216338fcff634029f64ffb6");
    write("models/b.glb", "BBB");
    store::look(f);
    CHECK(f.print != "2f73b0a09216338fcff634029f64ffb6");
    std::filesystem::remove_all(dir);
}

TEST(store_match_finds_mods_installed_by_hand) {
    using Fit = store::Match::Fit;
    std::vector<Mod> site;
    site.push_back(with_folders(10, "m3", "1.1", {{"m3", "BMW M3", "1.1", "p-m3", {"m3"}}, {"m3_wheels", "BMW M3 rims", "1.1", "p-w", {}}}));
    site.push_back(with_folders(11, "clio", "1.2", {{"clio", "Clio", "1.0", "p-clio", {"clio"}}}));
    site.push_back(with_folders(12, "event", "1.0", {{"my_event", "Long race", "", "p-event", {}}}));
    store::KnownFolders known;
    const auto one = [&](store::LocalFolder f) -> std::optional<store::Match> {
        const auto found = store::match_folders(site, {f}, known);
        return found.count(f.id) ? std::optional(found.at(f.id)) : std::nullopt;
    };
    // The same content, whatever the folder is called.
    auto m = one({"renamed", "", "x", "1.1", "p-m3", {"m3"}});
    CHECK(m && m->fit == Fit::Same && m->record.slug == "m3" && m->record.id == 10 && m->record.version == "1.1" && known.count("renamed"));
    // The same car with a lower version, by its own file's or by the site's name for it.
    m = one({"m3", "", "BMW M3", "1.0", "old", {"m3"}});
    CHECK(m && m->fit == Fit::Older && m->record.id == 0 && m->record.version == "1.0" && store::is_update(site[0], m->record));
    m = one({"clio", "", "Clio", "1.0", "old", {"clio"}});
    CHECK(m && m->fit == Fit::Older);
    // The same car and version but another content, a higher version, or none: nothing is claimed.
    for (const char* version : {"1.1", "2.0", ""}) {
        m = one({"m3", "", "BMW M3", version, "own", {"m3"}});
        CHECK(m && m->fit == Fit::Unsure && m->record.version == version && m->record.id == 10);
    }
    // Without cars the folder's and the mod's names have to agree.
    CHECK(one({"m3_wheels", "", "BMW M3 rims", "1.0", "old", {}})->fit == Fit::Older);
    CHECK(!one({"my_event", "", "Another race", "1.0", "x", {}}) && !one({"other", "", "Long race", "1.0", "x", {}}));
    CHECK(!one({"m3", "", "Not a car", "1.0", "x", {}}) && !one({"m3", "", "BMW M3", "1.0", "x", {"m3_csl"}}));

    // What once was the site's file is known for good: its author may forget to raise the version.
    known.clear();
    CHECK(one({"m3", "", "BMW M3", "1.1", "p-m3", {"m3"}})->fit == Fit::Same);
    known = store::read_known(store::write_known(known));
    CHECK(known.size() == 1 && store::read_known("{").empty() && store::read_known("[]").empty());
    site[0] = with_folders(20, "m3", "1.1b", {{"m3", "BMW M3", "1.1", "p-new", {"m3"}}});
    m = one({"m3", "", "BMW M3", "1.1", "p-m3", {"m3"}});
    CHECK(m && m->fit == Fit::Same && m->record.id == 10);
    CHECK(one({"m3", "", "BMW M3", "1.1", "changed", {"m3"}})->fit == Fit::Unsure);
}

TEST(store_match_tells_a_pack_from_its_cars) {
    const store::ModFolder a{"a", "A", "1", "pa", {"a"}}, b{"b", "B", "1", "pb", {"b"}};
    const std::vector<Mod> site{with_folders(1, "single", "1", {a}), with_folders(2, "pack", "1", {a, b}), with_folders(3, "twin-one", "1", {{"t", "T", "1", "pt", {"t"}}}),
                                with_folders(4, "twin-two", "1", {{"t", "T", "1", "pt", {"t"}}})};
    const store::LocalFolder la{"a", "", "A", "1", "pa", {"a"}}, lb{"b", "", "B", "1", "pb", {"b"}};
    store::KnownFolders known;
    auto m = store::match_folders(site, {la}, known);
    CHECK(m.size() == 1 && m.at("a").record.slug == "single");
    m = store::match_folders(site, {la, lb}, known);
    CHECK(m.size() == 2 && m.at("a").record.slug == "pack" && m.at("b").record.slug == "pack");
    known.clear();
    CHECK(store::match_folders(site, {{"t", "", "T", "1", "pt", {"t"}}}, known).empty()); // (two mods equally: not guessed)
}

TEST(store_match_by_name_where_the_site_says_no_folders) {
    using Fit = store::Match::Fit;
    std::vector<Mod> site{with_folders(1, "clio", "1.1", {}), with_folders(2, "one", "1", {}), with_folders(3, "two", "1", {})};
    site[0].name = "Renault Clio '03", site[1].name = site[2].name = "Same name";
    store::KnownFolders known;
    const auto fit = [&](const char* name, const char* version) -> std::optional<Fit> {
        const auto m = store::match_folders(site, {{"x", "", name, version, "p", {"c"}}}, known);
        return m.empty() ? std::nullopt : std::optional(m.at("x").fit);
    };
    CHECK(fit("Renault Clio 03", "1.0") == Fit::Older && fit("renault clio '03", "1.1") == Fit::Same && fit("Renault Clio '03", "") == Fit::Unsure);
    CHECK(!fit("Renault Clio", "1.0") && !fit("Same name", "0.1") && !fit("", "1"));
    CHECK(known.empty());
}

TEST(store_installed_list_with_matches) {
    using Link = store::Folder::Link;
    const store::Record old{0, "m3", "BMW M3", "1.0", "", "1.0"}, same{9, "clio", "Clio", "1", kSum, "1"}, odd{9, "gt", "GT", "", kSum, ""};
    const std::vector<store::Installed> in = store::installed_mods({{"m3", "M3", "1.0", "", old, Link::Older}, {"m3_wheels", "W", "1.0", "", old, Link::Older}, {"clio", "Clio", "1", "", same, Link::Same}, {"gt", "GT", "", "", odd, Link::Unsure}});
    CHECK(in.size() == 3);
    CHECK(in[0].folders.size() == 2 && in[0].by_hand && !in[0].unsure && in[0].version == "1.0");
    CHECK(!in[1].by_hand && !in[1].unsure && in[2].by_hand && in[2].unsure);
}

#if !defined(_WIN32)

namespace {

namespace fs = std::filesystem;

// The site: its answers by path. A file may be cut off (`cut` bytes sent, then the connection closed) the first times it is asked.
class Site {
public:
    struct Answer {
        int status = 200;
        std::string body, headers;
        size_t cut = 0; // > 0: where the first `cuts` answers end
        int cuts = 0;
        int slow_ms = 0; // before each 1000 bytes
    };
    std::map<std::string, Answer> answers;
    std::atomic<int> asked{0}, ranged{0};
    std::string posted; // the last POST, whole (read once its answer is here)
    std::string address;

    Site() {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t n = sizeof a;
        CHECK(::bind(fd_, reinterpret_cast<sockaddr*>(&a), n) == 0 && ::listen(fd_, 16) == 0);
        ::getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &n);
        address = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port));
        thread_ = std::thread([this] {
            for (int c; (c = ::accept(fd_, nullptr, nullptr)) >= 0; ::close(c))
                if (!stopping_) serve(c);
                else return void(::close(c));
        });
    }
    ~Site() { stop(); }
    void stop() {
        if (fd_ < 0) return;
        // A connection of our own ends the wait for one: shutdown() on a listening socket does not on macOS.
        stopping_ = true;
        sockaddr_in a{};
        socklen_t n = sizeof a;
        ::getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &n);
        const int wake = ::socket(AF_INET, SOCK_STREAM, 0);
        ::connect(wake, reinterpret_cast<sockaddr*>(&a), n);
        ::shutdown(fd_, SHUT_RDWR);
        thread_.join();
        ::close(wake);
        ::close(fd_), fd_ = -1;
    }

private:
    std::atomic<bool> stopping_{false};
    void serve(int c) {
        std::string in;
        char part[1024];
        while (in.find("\r\n\r\n") == std::string::npos) {
            const ssize_t n = ::recv(c, part, sizeof part, 0);
            if (n <= 0) return;
            in.append(part, size_t(n));
        }
        ++asked;
        {
            // (a body, once its headers are here)
            const size_t length = in.find("Content-Length: "), body = in.find("\r\n\r\n") + 4;
            const size_t wanted = length == std::string::npos ? 0 : size_t(std::atoll(in.c_str() + length + 16));
            while (in.size() < body + wanted) {
                const ssize_t n = ::recv(c, part, sizeof part, 0);
                if (n <= 0) return;
                in.append(part, size_t(n));
            }
            if (in.rfind("POST ", 0) == 0) posted = in;
        }
        const size_t from = in.find(' ') + 1;
        const auto it = answers.find(in.substr(from, in.find(' ', from) - from));
        Answer none{404, R"({"error":"not found"})", "", 0, 0, 0};
        Answer& a = it == answers.end() ? none : it->second;
        size_t start = 0;
        if (const size_t r = in.find("Range: bytes="); r != std::string::npos && a.status == 200) start = size_t(std::atoll(in.c_str() + r + 13)), ++ranged;
        const std::string body = a.body.substr(std::min(start, a.body.size()));
        std::string out = "HTTP/1.1 " + std::to_string(start ? 206 : a.status) + " X\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n" + a.headers + "\r\n";
        const size_t head = out.size();
        out += body;
        if (a.cuts > 0) --a.cuts, out.resize(std::min(out.size(), head + a.cut));
        for (size_t at = 0; at < out.size();) {
            const ssize_t n = ::send(c, out.data() + at, std::min<size_t>(out.size() - at, a.slow_ms ? 1000 : 60000), MSG_NOSIGNAL);
            if (n <= 0) return;
            at += size_t(n);
            if (a.slow_ms) std::this_thread::sleep_for(std::chrono::milliseconds(a.slow_ms));
        }
    }
    int fd_ = -1;
    std::thread thread_;
};

struct Rig {
    Site site;
    fs::path dir;
    std::string data, mods;
    std::unique_ptr<store::Store> store;

    explicit Rig(const char* name) : dir(fs::temp_directory_path() / (std::string("gt4r-store-") + name + std::to_string(::getpid()))) {
        fs::remove_all(dir);
        fs::create_directories(dir / "mods");
        data = dir.string() + "/", mods = data + "mods";
        open();
    }
    ~Rig() {
        store.reset();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    void open() { store.reset(), store = std::make_unique<store::Store>(data, mods, site.address); }

    // A mod with one version on the site.
    Mod offer(int id, const std::string& version, const std::string& folder = "bmw-m3/", size_t weight = 3000) {
        std::string heavy;
        u32 x = u32(id);
        for (size_t i = 0; i < weight; ++i) x = x * 1103515245 + 12345, heavy += char(x >> 16); // (does not shrink)
        const std::string ini = "[mod]\nname = BMW M3\nversion = " + version + "\n";
        const auto bytes = [](const std::string& s) { return Bytes(s.begin(), s.end()); };
        const Bytes zip = gt3r::write_zip({{folder + "mod.ini", bytes(ini)}, {folder + "files/a.bin", bytes(heavy)}});
        Site::Answer a;
        a.body.assign(zip.begin(), zip.end());
        site.answers["/api/v1/versions/" + std::to_string(id) + "/download"] = a;
        Mod m;
        m.id = id, m.slug = "bmw-m3", m.name = "BMW M3", m.version = version, m.size = zip.size(), m.sha256 = gt3r::sha256_hex(zip);
        return m;
    }
    Site::Answer& file(int id) { return site.answers["/api/v1/versions/" + std::to_string(id) + "/download"]; }

    bool until(const std::function<bool()>& done, bool may_install = true, int seconds = 20) {
        for (int i = 0; i < seconds * 200; ++i) {
            store->poll(may_install);
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }
    store::Job::Stage run(const Mod& m, std::vector<std::string> before = {}) {
        store->install(m, std::move(before));
        CHECK(until([&] { return store->job(m.slug)->ended() || store->job(m.slug)->stage == store::Job::Stage::Asking; }));
        return store->job(m.slug)->stage;
    }
    std::string error() { return store->job("bmw-m3")->error; }
    std::string version() const {
        const auto t = host::read_text(mods + "/bmw-m3/mod.ini");
        return t ? t->substr(t->find("version = ") + 10, 3) : "";
    }
    // Nothing of a download or a half unpacked mod is left beside the mods.
    bool tidy() const { return !fs::exists(dir / "mods-store-staging") && (!fs::exists(dir / "mods-download") || fs::is_empty(dir / "mods-download")); }
};
using Stage = store::Job::Stage;

// (a system without libcurl cannot run these: the runner has it)
bool no_curl() {
    http::Client c;
    std::string out;
    const http::Response r = http::get_text(c, "http://127.0.0.1:1/", 10, out, [] { return false; });
    if (r.error.find("libcurl") == std::string::npos) return false;
    std::printf("  no libcurl on this system: skipped\n");
    return true;
}

} // namespace

TEST(store_installs_a_mod_and_its_update) {
    if (no_curl()) return;
    Rig t("install");
    const Mod one = t.offer(1, "1.0"), two = t.offer(2, "1.1");
    CHECK(t.run(one) == Stage::Installed);
    CHECK(t.store->take_installed() && !t.store->take_installed());
    CHECK(t.version() == "1.0" && t.tidy());
    const std::optional<store::Record> r = store::read_record(*host::read_text(t.mods + "/bmw-m3/" + store::kRecordFile));
    CHECK(r && r->id == 1 && r->slug == "bmw-m3" && r->version == "1.0" && r->own_version == "1.0" && r->sha256 == one.sha256);
    CHECK(store::is_update(two, *r));
    CHECK(t.run(two) == Stage::Installed); // (its own folder: nothing to ask)
    CHECK(t.version() == "1.1" && t.tidy());
    CHECK(store::read_record(*host::read_text(t.mods + "/bmw-m3/" + store::kRecordFile))->id == 2);
    // An update whose folder has another name takes the old one's place.
    const Mod three = t.offer(3, "1.2", "bmw-m3-v12/");
    CHECK(t.run(three, {"bmw-m3"}) == Stage::Installed);
    CHECK(!fs::exists(t.mods + "/bmw-m3") && fs::exists(t.mods + "/bmw-m3-v12/files/a.bin"));
}

TEST(store_asks_before_it_replaces_a_mod_installed_by_hand) {
    if (no_curl()) return;
    Rig t("hand");
    fs::create_directories(t.mods + "/bmw-m3");
    CHECK(host::write_text(t.mods + "/bmw-m3/mod.ini", "[mod]\nname = Mine\nversion = 0.5\n"));
    const Mod one = t.offer(1, "1.0");
    CHECK(t.run(one) == Stage::Asking);
    CHECK(t.store->job("bmw-m3")->replaces == std::vector<std::string>{"Mine 0.5"});
    t.store->answer("bmw-m3", false);
    CHECK(t.store->job("bmw-m3")->stage == Stage::Cancelled && t.version() == "0.5" && t.tidy());
    CHECK(t.run(one) == Stage::Asking);
    t.store->answer("bmw-m3", true);
    CHECK(t.until([&] { return t.store->job("bmw-m3")->ended(); }));
    CHECK(t.version() == "1.0");
}

TEST(store_updates_a_mod_it_knows_though_installed_by_hand) {
    if (no_curl()) return;
    Rig t("known");
    for (const char* sub : {"bmw-m3", "m3_old/cars", "m3_old_wheels/wheels"}) fs::create_directories(t.mods + "/" + sub);
    CHECK(host::write_text(t.mods + "/bmw-m3/mod.ini", "[mod]\nname = BMW M3\nversion = 0.5\n"));
    CHECK(t.run(t.offer(1, "1.0"), {"bmw-m3", "m3_old", "m3_old_wheels"}) == Stage::Installed); // (asked by the page, not again)
    CHECK(t.version() == "1.0" && !fs::exists(t.mods + "/m3_old") && fs::exists(t.mods + "/m3_old_wheels")); // (other cars may use the wheels)
}

TEST(store_failed_updates_keep_the_old_version) {
    if (no_curl()) return;
    Rig t("failed");
    CHECK(t.run(t.offer(1, "1.0")) == Stage::Installed);
    Mod bad = t.offer(2, "1.1");
    t.file(2).body[t.file(2).body.size() / 2] ^= 1;
    CHECK(t.run(bad) == Stage::Failed && t.error().find("damaged") != std::string::npos);
    CHECK(t.version() == "1.0" && t.tidy());
    bad = t.offer(3, "1.2");
    t.file(3).body += "more";
    CHECK(t.run(bad) == Stage::Failed && t.version() == "1.0" && t.tidy());
    bad = t.offer(4, "1.3");
    t.site.answers.erase("/api/v1/versions/4/download");
    CHECK(t.run(bad) == Stage::Failed && t.error().find("no longer on the site") != std::string::npos);
    // Not a mod: an archive with nothing of the game's in it, and one that reaches out of its folder.
    for (const char* name : {"readme.txt", "../out/mod.ini"}) {
        const Bytes zip = gt3r::write_zip({{name, Bytes{'h', 'i'}}});
        bad.id = 5, bad.size = zip.size(), bad.sha256 = gt3r::sha256_hex(zip);
        t.file(5).body.assign(zip.begin(), zip.end());
        CHECK(t.run(bad) == Stage::Failed && t.error().find("cannot be installed by the game") != std::string::npos);
    }
    bad = t.offer(6, "1.4");
    bad.size = 1ull << 60; // (no disk has this)
    CHECK(t.run(bad) == Stage::Failed && t.error().find("free space") != std::string::npos);
    CHECK(t.version() == "1.0" && t.tidy() && !fs::exists(t.dir / "out"));
}

TEST(store_goes_on_with_a_broken_download) {
    if (no_curl()) return;
    Rig t("resume");
    const Mod m = t.offer(1, "1.0", "bmw-m3/", 200000);
    t.file(1).cut = 70000, t.file(1).cuts = 2;
    CHECK(t.run(m) == Stage::Installed);
    CHECK(t.site.asked == 3 && t.site.ranged == 2 && t.version() == "1.0");
}

TEST(store_cancels_a_download) {
    if (no_curl()) return;
    Rig t("cancel");
    const Mod m = t.offer(1, "1.0", "bmw-m3/", 300000);
    t.file(1).slow_ms = 10;
    t.store->install(m);
    CHECK(t.until([&] { return t.store->job("bmw-m3")->done() > 5000; }));
    t.store->cancel("bmw-m3");
    CHECK(t.until([&] { return t.store->job("bmw-m3")->ended(); }, true, 5));
    CHECK(t.store->job("bmw-m3")->stage == Stage::Cancelled && t.version().empty() && t.tidy());
    // The game closed in the middle: nothing is left at the next start.
    t.store->install(m);
    CHECK(t.until([&] { return t.store->job("bmw-m3")->done() > 5000; }));
    t.open();
    CHECK(t.tidy() && t.version().empty());
}

TEST(store_waits_with_the_install_until_it_may) {
    if (no_curl()) return;
    Rig t("race");
    t.store->install(t.offer(1, "1.0"));
    CHECK(t.until([&] { return t.store->job("bmw-m3")->stage == Stage::Ready; }, false));
    t.store->poll(false);
    CHECK(t.version().empty());
    CHECK(t.until([&] { return t.store->job("bmw-m3")->ended(); }));
    CHECK(t.version() == "1.0");
}

TEST(store_lists_pages_and_goes_offline) {
    if (no_curl()) return;
    Rig t("list");
    // A site without the store's own route: page after page.
    std::string second = entry("");
    second.replace(second.find("bmw-m3"), 6, "second");
    t.site.answers["/api/v1/mods?game=gt4r"] = {200, "[" + entry("") + "]", "x-gtmods-next-cursor: 99\r\n", 0, 0, 0};
    t.site.answers["/api/v1/mods?game=gt4r&before=99"] = {200, "[" + second + "," + entry("") + "]", "", 0, 0, 0};
    t.store->refresh();
    CHECK(t.until([&] { return !t.store->loading(); }));
    CHECK(t.store->list() == store::Store::List::Ready && t.store->mods().size() == 2 && t.store->find("second") && !t.store->find("third"));
    // The store's own route, once the site has it.
    t.site.answers["/api/v1/store/gt4r"] = {200, "{\"mods\":[" + entry(",\"author\":\"maker\"") + "]}", "", 0, 0, 0};
    t.store->refresh();
    CHECK(t.until([&] { return !t.store->loading(); }));
    CHECK(t.store->mods().size() == 1 && t.store->mods()[0].author == "maker");
    // An answer that is none, then no site at all: the list stays, with the reason beside it.
    t.site.answers["/api/v1/store/gt4r"].body = "<html>";
    t.store->refresh();
    CHECK(t.until([&] { return !t.store->loading(); }));
    CHECK(t.store->mods().size() == 1 && !t.store->list_error().empty());
    t.site.stop();
    t.store->refresh();
    CHECK(t.until([&] { return !t.store->loading(); }));
    CHECK(t.store->mods().size() == 1 && t.store->list_error().find("online") != std::string::npos);
    // The next start has it at once; a start with none kept says why.
    t.open();
    t.store->open_saved(true);
    CHECK(t.until([&] { return !t.store->loading(); }));
    CHECK(t.store->list() == store::Store::List::Ready && t.store->mods().size() == 1);
    fs::remove(t.dir / "mod-store-list.json");
    t.open();
    t.store->open_saved(true);
    CHECK(t.until([&] { return t.store->list() == store::Store::List::Failed; }));
    CHECK(t.store->list_error().find("online") != std::string::npos);
}

TEST(store_votes_reach_the_site) {
    if (no_curl()) return;
    Rig t("votes");
    t.site.answers["/api/v1/store/gt4r"] = {200, "{\"mods\":[" + entry(",\"votes\":0") + "]}", "", 0, 0, 0};
    t.store->refresh();
    CHECK(t.until([&] { return !t.store->loading(); }));
    CHECK(t.store->rates() && t.store->vote("bmw-m3").stars == 0 && !fs::exists(t.dir / "mod-store-votes.json"));
    const Mod mod = *t.store->find("bmw-m3");
    const std::string rating = "/api/v1/mods/gt4r/bmw-m3/rating";
    const auto give = [&](int stars) {
        t.store->rate(mod, stars);
        CHECK(t.store->vote("bmw-m3").sending);
        t.store->rate(mod, 1); // (one at a time)
        CHECK(t.until([&] { return !t.store->vote("bmw-m3").sending; }));
        return t.store->vote("bmw-m3");
    };
    const auto key = [&] { return t.site.posted.substr(t.site.posted.find("\"voter\":\"") + 9, 64); };
    t.site.answers[rating] = {200, R"({"rating":4,"votes":3,"rating_score":3.69,"yours":4,"own":false})", "", 0, 0, 0};
    store::Store::Vote v = give(4);
    CHECK(v.sent && v.stars == 4 && v.error.empty());
    CHECK(t.site.posted.find("Content-Type: application/json\r\n") != std::string::npos && t.site.posted.find("{\"stars\":4,\"voter\":\"") != std::string::npos);
    CHECK(t.store->find("bmw-m3")->votes == 3 && t.store->find("bmw-m3")->rating == 4 && t.store->find("bmw-m3")->score == 3.69);
    const std::string first = key();
    CHECK(store::good_sha256(first) && host::read_text(t.data + "mod-store-votes.json")->find(first) == std::string::npos);
    // The next start: the same player, who may vote anew; what the site refuses leaves the vote as it was.
    t.open();
    t.store->open_saved(false);
    CHECK(t.until([&] { return t.store->list() == store::Store::List::Ready; }));
    CHECK(t.store->vote("bmw-m3").stars == 4);
    t.site.answers[rating] = {429, R"({"error":"Too many ratings from your connection"})", "", 0, 0, 0};
    v = give(2);
    CHECK(!v.sent && v.stars == 4 && v.error == "Too many ratings from your connection.");
    CHECK(key() == first);
    for (const int status : {404, 500}) {
        t.site.answers[rating].status = status;
        v = give(2);
        CHECK(!v.sent && v.stars == 4 && !v.error.empty());
    }
    t.site.answers[rating] = {200, "<html>", "", 0, 0, 0};
    CHECK(!give(2).sent);
    t.site.answers[rating] = {200, R"({"votes":2,"rating":5,"rating_score":3.93,"yours":0})", "", 0, 0, 0};
    v = give(0);
    CHECK(v.sent && v.stars == 0 && t.store->find("bmw-m3")->votes == 2);
    CHECK(key() == first);
    t.site.stop();
    v = give(5);
    CHECK(!v.sent && v.stars == 0 && v.error.find("online") != std::string::npos);
}

TEST(store_pictures_that_are_missing_do_no_harm) {
    if (no_curl()) return;
    Rig t("pictures");
    t.site.answers["/api/v1/versions/1/thumbnail"] = {200, "<html>", "", 0, 0, 0};
    store::Picture p;
    for (const store::PictureKey key : {store::PictureKey{1, 0}, store::PictureKey{2, 0}, store::PictureKey{2, 3}}) {
        CHECK(t.store->picture(key, p) == store::Store::PictureState::Loading);
        CHECK(t.until([&] { return t.store->picture(key, p) == store::Store::PictureState::Missing; }));
    }
    CHECK(t.site.asked == 3);
}

#endif
