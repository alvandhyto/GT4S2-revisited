#include "gt4r/store/match.h"

#include "gt4r/save/host_files.h"

#include "base/config.h"
#include "base/sha256.h"
#include "formats/json.h"

#include <algorithm>
#include <filesystem>
#include <set>

namespace gt4r::store {

namespace fs = std::filesystem;
using gt3r::to_lower;
using gt3r::json::Value;

namespace {

constexpr size_t kMostFiles = 400'000;
constexpr std::uintmax_t kLargestIni = 64 << 10;

std::string utf8(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

std::optional<gt3r::IniDocument> ini_of(const fs::path& path) {
    std::error_code ec;
    if (const auto size = fs::file_size(path, ec); ec || size > kLargestIni) return std::nullopt;
    std::optional<gt3r::IniDocument> ini = gt3r::IniDocument::load(utf8(path));
    if (ini) ini->drop_value_comments();
    return ini;
}
// Letters' case apart, the last of a key; as modfolders.go reads them.
std::string value_of(const gt3r::IniDocument& ini, const char* section, const char* key) {
    std::string out;
    for (const auto& s : ini.sections())
        if (to_lower(s.name) == section)
            for (const auto& [k, v] : s.entries)
                if (to_lower(k) == key) out = v;
    return out;
}

// Files that archivers and file managers add.
bool clutter(const std::string& path) {
    const std::string base = path.substr(path.rfind('/') + 1);
    return path[0] == '.' || path.find("/.") != std::string::npos || base == "Thumbs.db" || base == "desktop.ini";
}

// A name for comparing: letters and digits only.
std::string bare(const std::string& name) {
    std::string out;
    for (const char c : to_lower(plain_text(name)))
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
    return out;
}

bool share(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    return std::any_of(a.begin(), a.end(), [&](const std::string& s) { return std::binary_search(b.begin(), b.end(), s); });
}

// How well a folder here is one of the site's; 0: it is not. The same content is certain. Else its cars tell, or for a mod without cars
// both the folder's and the mod's names (one alone may be anyone's: "textures", "my_event").
int likeness(const LocalFolder& here, const ModFolder& site) {
    int n = !here.print.empty() && here.print == site.print ? 16 : 0;
    const bool id = !site.id.empty() && to_lower(here.id) == to_lower(site.id);
    const bool name = !here.name.empty() && bare(here.name) == bare(site.name);
    if (here.cars.empty() != site.cars.empty()) return 0;
    if (here.cars.empty()) return n || (id && name) ? n + 2 * id + name : 0;
    const bool equal = here.cars == site.cars;
    if (!n && !equal && !((id || name) && share(here.cars, site.cars))) return 0;
    return n + (equal ? 4 : 1) + 2 * id + name;
}

} // namespace

void look(LocalFolder& f) {
    const fs::path root(std::u8string(f.root.begin(), f.root.end()));
    if (const auto ini = ini_of(root / "mod.ini")) f.name = value_of(*ini, "mod", "name"), f.version = value_of(*ini, "mod", "version");
    std::vector<std::string> lines;
    std::set<std::string> cars;
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator() && lines.size() < kMostFiles; it.increment(ec)) {
        std::error_code e;
        if (!it->is_regular_file(e) || it->is_symlink(e)) continue;
        const std::string path = utf8(it->path().lexically_relative(root)), low = to_lower(path);
        if (low == "mod.ini" || clutter(path)) continue;
        const auto size = it->file_size(e);
        if (e) continue;
        lines.push_back(path + "\t" + std::to_string(size) + "\n");
        if (low.starts_with("cars/") && low.ends_with(".ini") && low.find('/', 5) == std::string::npos)
            if (const auto ini = ini_of(it->path()))
                if (const std::string label = to_lower(value_of(*ini, "car", "label")); !label.empty()) cars.insert(label);
    }
    f.cars.assign(cars.begin(), cars.end());
    f.print.clear();
    if (lines.empty() || ec) return;
    std::sort(lines.begin(), lines.end());
    gt3r::Sha256 sum;
    for (const std::string& l : lines) sum.update({reinterpret_cast<const u8*>(l.data()), l.size()});
    static constexpr char kHex[] = "0123456789abcdef";
    const auto bytes = sum.finish();
    for (size_t i = 0; i < 16; ++i) f.print += kHex[bytes[i] >> 4], f.print += kHex[bytes[i] & 15];
}

std::string write_known(const KnownFolders& known) {
    Value out = Value::empty_object();
    for (const auto& [folder, k] : known) {
        Value v = Value::empty_object();
        v.set("print", Value::of_string(k.print)), v.set("record", Value::parse(write_record(k.record)));
        out.set(folder, std::move(v));
    }
    return out.dump() + "\n";
}

KnownFolders read_known(std::string_view json) {
    KnownFolders out;
    try {
        const Value v = Value::parse(json);
        for (const auto& [folder, k] : v.members())
            if (const std::optional<Record> r = read_record(k["record"].dump()); r && !k["print"].string().empty()) out[folder] = {k["print"].string(), *r};
    } catch (const std::exception&) {
    }
    return out;
}

std::map<std::string, Match> match_folders(const std::vector<Mod>& mods, const std::vector<LocalFolder>& folders, KnownFolders& known) {
    struct Candidate {
        const Mod* mod;
        const ModFolder* folder;
        int likeness;
    };
    std::map<std::string, std::vector<const Mod*>> by_name; // (the mods the site has not said the folders of)
    std::map<std::string, const Mod*> by_slug;
    std::multimap<std::string, std::pair<const Mod*, const ModFolder*>> by_key; // a print, a car or a folder's name
    for (const Mod& m : mods) {
        by_slug[m.slug] = &m;
        if (m.folders.empty()) by_name[bare(m.name)].push_back(&m);
        for (const ModFolder& f : m.folders) {
            if (!f.print.empty()) by_key.insert({"p" + f.print, {&m, &f}});
            if (!f.id.empty()) by_key.insert({"i" + to_lower(f.id), {&m, &f}});
            for (const std::string& c : f.cars) by_key.insert({"c" + c, {&m, &f}});
        }
    }

    std::map<const LocalFolder*, std::vector<Candidate>> best; // each folder's likeliest, one for a mod
    std::map<const Mod*, std::set<const ModFolder*>> here;     // how much of a mod is here
    for (const LocalFolder& f : folders) {
        std::vector<std::string> keys{"p" + f.print, "i" + to_lower(f.id)};
        for (const std::string& c : f.cars) keys.push_back("c" + c);
        std::vector<Candidate>& list = best[&f];
        int top = 1;
        for (const std::string& key : keys) {
            const auto [from, to] = by_key.equal_range(key);
            for (auto at = from; at != to; ++at) {
                const auto [mod, folder] = at->second;
                const int n = likeness(f, *folder);
                if (n) here[mod].insert(folder);
                if (n < top) continue;
                if (n > top) list.clear(), top = n;
                if (std::none_of(list.begin(), list.end(), [&](const Candidate& c) { return c.mod == mod; })) list.push_back({mod, folder, n});
            }
        }
    }

    std::map<std::string, Match> out;
    for (const LocalFolder& f : folders) {
        // Several mods with the same folder (a car on its own and in a pack): the one that is here with most of its folders, then the
        // one with more of them.
        const std::vector<Candidate>& list = best[&f];
        const Candidate* pick = nullptr;
        bool tie = false;
        for (const Candidate& c : list) {
            if (!pick) {
                pick = &c;
                continue;
            }
            const size_t a = here[c.mod].size() * pick->mod->folders.size(), b = here[pick->mod].size() * c.mod->folders.size();
            const size_t more = here[c.mod].size(), less = here[pick->mod].size();
            if (a > b || (a == b && more > less)) pick = &c, tie = false;
            else if (a == b && more == less) tie = true;
        }
        const auto record = [&](const Mod& m, s64 id) { return Record{id, m.slug, m.name, id ? m.version : f.version, id ? m.sha256 : std::string(), f.version}; };
        if (pick && !tie && !f.print.empty() && pick->folder->print == f.print) {
            const Match m{record(*pick->mod, pick->mod->id), Match::Fit::Same};
            out[f.id] = m, known[f.id] = {f.print, m.record};
            continue;
        }
        if (const auto k = known.find(f.id); k != known.end() && !f.print.empty() && k->second.print == f.print && by_slug.count(k->second.record.slug)) {
            Match m{k->second.record, Match::Fit::Same};
            m.record.own_version = f.version;
            out[f.id] = std::move(m);
            continue;
        }
        const Mod* mod = pick && !tie ? pick->mod : nullptr;
        std::string there = mod ? pick->folder->version : "";
        bool same = false;
        if (!mod && list.empty() && !f.name.empty()) {
            const auto named = by_name.find(bare(f.name));
            if (named == by_name.end() || named->first.empty() || named->second.size() != 1) continue;
            mod = named->second[0];
            same = !f.version.empty() && !newer_version(mod->version, f.version) && !newer_version(f.version, mod->version);
        }
        if (!mod) continue;
        // (what is shown is the version of the copy here, unless it is the site's)
        const bool older = !f.version.empty() && (newer_version(there, f.version) || newer_version(mod->version, f.version));
        Match m{record(*mod, older ? 0 : mod->id), older ? Match::Fit::Older : same ? Match::Fit::Same : Match::Fit::Unsure};
        if (m.fit != Match::Fit::Same) m.record.version = f.version;
        out[f.id] = std::move(m);
    }
    return out;
}

} // namespace gt4r::store
