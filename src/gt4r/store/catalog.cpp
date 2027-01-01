#include "gt4r/store/catalog.h"

#include "formats/json.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>

namespace gt4r::store {

using gt3r::json::Value;

namespace {

constexpr u64 kLargest = 64ull << 30;
constexpr size_t kNameLength = 120, kTextLength = 20000;

char lower(char c) { return char(std::tolower(static_cast<unsigned char>(c))); }
bool digit(char c) { return c >= '0' && c <= '9'; }

// The next character of `s` from `at`, which moves past it; an odd byte is 0xFFFD.
u32 next_char(std::string_view s, size_t& at) {
    const u8 c = u8(s[at++]);
    if (c < 0x80) return c;
    const int more = c >= 0xF0 && c < 0xF5 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 ? 1 : 0;
    if (!more || c >= 0xF5) return 0xFFFD;
    u32 out = c & (0x3Fu >> more);
    for (int i = 0; i < more; ++i) {
        if (at >= s.size() || (u8(s[at]) & 0xC0) != 0x80) return 0xFFFD;
        out = out << 6 | (u8(s[at++]) & 0x3Fu);
    }
    return out;
}

void put(std::string& out, u32 c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | c >> 6), out += char(0x80 | (c & 63));
    else out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
}

// Latin letters without their accents, in lower case: what a search compares.
std::string folded(std::string_view s) {
    static constexpr std::string_view kLatin = // U+00C0 .. U+00FF
        "aaaaaaaceeeeiiiidnooooo ouuuuypsaaaaaaaceeeeiiiidnooooo ouuuuypy";
    std::string out;
    for (size_t at = 0; at < s.size();) {
        const u32 c = next_char(s, at);
        if (c < 0x80) out += lower(char(c));
        else if (c >= 0xC0 && c < 0x100) out += kLatin[c - 0xC0];
        else if (c != 0xFFFD && c < 0x10000) put(out, c);
    }
    return out;
}

u64 whole(const Value& v) {
    const double d = v.number(-1);
    return d >= 0 && d < 9e15 ? u64(d) : 0;
}

Type type_of(const std::string& category, const std::string& collection) {
    if (collection == "gt4-rebadged") return Type::Rebadged;
    if (category == "cars") return Type::Cars;
    if (category == "tracks") return Type::Courses;
    if (category == "liveries") return Type::Liveries;
    if (category == "textures") return Type::Textures;
    if (category == "audio") return Type::Sounds;
    if (category == "gameplay") return Type::Gameplay;
    return Type::Extras; // (extras, utilities, and what the site may add)
}

// A mod without votes has "votes":0 alone; a site without ratings says nothing.
void read_rating(const Value& v, Mod& m) {
    if (!v["votes"].is_number()) return;
    m.votes = std::clamp(v["votes"].integer(), 0, 1'000'000'000), m.rating = 0, m.score = 0;
    const double stars = v["rating"].number();
    if (m.votes && stars >= 1 && stars <= 5) m.rating = float(std::lround(stars * 2)) / 2, m.score = std::clamp(v["rating_score"].number(), 0.0, 5.0);
    else m.votes = 0;
}

std::vector<Mod> read_mods(const Value& list) {
    if (!list.is_array()) throw FormatError("not a list of mods");
    std::vector<Mod> out;
    out.reserve(list.size());
    for (const Value& v : list.items()) {
        if (v["game"].string() != kGame) continue;
        Mod m;
        m.id = s64(whole(v["id"])), m.size = whole(v["size_bytes"]), m.slug = v["slug"].string(), m.sha256 = v["sha256"].string();
        m.name = plain_text(v["name"].string().substr(0, kNameLength * 4));
        if (m.id <= 0 || !m.size || m.size > kLargest || m.name.empty() || !good_slug(m.slug) || !good_sha256(m.sha256)) continue;
        m.make = plain_text(v["make_label"].string()), m.author = plain_text(v["author"].string()), m.version = plain_text(v["version"].string()).substr(0, 40);
        m.updated = v["updated"].string().substr(0, 10);
        m.downloads = v["downloads"].integer();
        if (v.has("pictures")) m.pictures = std::clamp(v["pictures"].integer(), 0, 9);
        read_rating(v, m);
        m.type = type_of(v["category"].string(), v["collection"].string());
        for (const Value& f : v["folders"].items()) {
            if (m.folders.size() == 400) break;
            ModFolder& to = m.folders.emplace_back();
            to.id = f["id"].string().substr(0, 48), to.name = f["name"].string().substr(0, kNameLength * 4), to.version = f["version"].string().substr(0, 40);
            to.print = f["print"].string().substr(0, 32);
            for (const Value& c : f["cars"].items())
                if (to.cars.size() < 400) to.cars.push_back(c.string().substr(0, 64));
            std::sort(to.cars.begin(), to.cars.end());
        }
        out.push_back(std::move(m));
    }
    return out;
}

struct Version {
    std::vector<u64> number;
    std::string rest;
    bool early = false; // before the one it names: 2.0-rc1
};

Version read_version(std::string_view text) {
    std::string s;
    for (const char c : text) s += lower(c);
    size_t at = s.size() > 1 && s[0] == 'v' && digit(s[1]) ? 1 : 0;
    Version v;
    while (at < s.size() && digit(s[at])) {
        u64 n = 0;
        for (; at < s.size() && digit(s[at]); ++at) n = std::min<u64>(n * 10 + u64(s[at] - '0'), 1ull << 50);
        v.number.push_back(n);
        if (at + 1 < s.size() && s[at] == '.' && digit(s[at + 1])) ++at;
        else break;
    }
    while (!v.number.empty() && v.number.back() == 0) v.number.pop_back();
    v.rest = s.substr(at);
    const size_t word = v.rest.find_first_not_of("._- ");
    const std::string_view w = word == std::string::npos ? std::string_view() : std::string_view(v.rest).substr(word);
    for (const std::string_view early : {"rc", "beta", "alpha", "pre"}) v.early = v.early || w.substr(0, early.size()) == early;
    if (!w.empty() && (w[0] == 'a' || w[0] == 'b')) v.early = v.early || w.size() == 1 || digit(w[1]); // (0.1b, 1.0b2)
    return v;
}

} // namespace

const char* type_name(Type t) {
    static constexpr const char* kNames[kTypes] = {"Cars", "Courses", "Liveries", "Textures", "Sounds", "Gameplay", "Extras", "Rebadged"};
    return kNames[std::clamp(int(t), 0, kTypes - 1)];
}

const char* sort_name(Sort s) {
    static constexpr const char* kNames[kSorts] = {"Newest", "Highest rated", "Most popular", "Name (A-Z)", "Oldest", "Largest"};
    return kNames[std::clamp(int(s), 0, kSorts - 1)];
}

bool good_slug(std::string_view slug) {
    if (slug.empty() || slug.size() > 100 || slug[0] == '-') return false;
    return std::all_of(slug.begin(), slug.end(), [](char c) { return digit(c) || (c >= 'a' && c <= 'z') || c == '-'; });
}

bool good_sha256(std::string_view hex) {
    return hex.size() == 64 && std::all_of(hex.begin(), hex.end(), [](char c) { return digit(c) || (c >= 'a' && c <= 'f'); });
}

std::vector<Mod> parse_store(std::string_view json) { return read_mods(Value::parse(json)["mods"]); }
std::vector<Mod> parse_mods_page(std::string_view json) { return read_mods(Value::parse(json)); }

std::string write_store(const std::vector<Mod>& mods) {
    static constexpr const char* kCategories[kTypes] = {"cars", "tracks", "liveries", "textures", "audio", "gameplay", "extras", "extras"};
    Value list;
    for (const Mod& m : mods) {
        Value v = Value::empty_object();
        v.set("game", Value::of_string(kGame)), v.set("id", Value::of_number(double(m.id))), v.set("slug", Value::of_string(m.slug));
        v.set("name", Value::of_string(m.name)), v.set("make_label", Value::of_string(m.make)), v.set("author", Value::of_string(m.author));
        v.set("version", Value::of_string(m.version)), v.set("sha256", Value::of_string(m.sha256)), v.set("updated", Value::of_string(m.updated));
        v.set("size_bytes", Value::of_number(double(m.size))), v.set("downloads", Value::of_number(m.downloads));
        v.set("category", Value::of_string(kCategories[size_t(m.type)]));
        if (m.type == Type::Rebadged) v.set("collection", Value::of_string("gt4-rebadged"));
        if (m.pictures >= 0) v.set("pictures", Value::of_number(m.pictures));
        if (m.votes >= 0) v.set("votes", Value::of_number(m.votes));
        if (m.votes > 0) v.set("rating", Value::of_number(double(m.rating))), v.set("rating_score", Value::of_number(m.score));
        Value folders;
        for (const ModFolder& f : m.folders) {
            Value to = Value::empty_object();
            to.set("id", Value::of_string(f.id)), to.set("name", Value::of_string(f.name)), to.set("version", Value::of_string(f.version)), to.set("print", Value::of_string(f.print));
            Value cars;
            for (const std::string& c : f.cars) cars.push(Value::of_string(c));
            if (!f.cars.empty()) to.set("cars", std::move(cars));
            folders.push(std::move(to));
        }
        if (!m.folders.empty()) v.set("folders", std::move(folders));
        list.push(std::move(v));
    }
    Value out = Value::empty_object();
    out.set("mods", std::move(list));
    return out.dump() + "\n";
}

int parse_rating(std::string_view json, Mod& mod) {
    const Value v = Value::parse(json);
    if (!v["votes"].is_number()) throw FormatError("not a mod's rating");
    read_rating(v, mod);
    return std::clamp(v["yours"].integer(), 0, 5);
}

Details parse_details(std::string_view json) {
    const Value v = Value::parse(json);
    const Value& newest = v["versions"][size_t(0)];
    if (v["game"].string() != kGame || !newest.is_object()) throw FormatError("not a mod's page");
    Details d;
    d.id = s64(whole(newest["id"]));
    d.author = plain_text(v["username"].string());
    d.description = plain_text(v["description"].string().substr(0, kTextLength), true);
    d.changes = plain_text(newest["changelog"].string().substr(0, kTextLength), true);
    d.license = plain_text(newest["license"].string());
    d.pictures = newest.has("pictures") ? std::clamp(newest["pictures"].integer(), 0, 9) : int(newest["has_screenshot"].boolean());
    return d;
}

Shelf shelf_moved(Shelf at, int by, int count, int columns, int lines) {
    if (count <= 0) return {};
    const int all = (count + columns - 1) / columns;
    at.cursor = std::clamp(at.cursor, 0, count - 1);
    int to = at.cursor + by;
    if (std::abs(by) >= columns * lines) {
        at.first += by / columns;
        to = std::clamp(to, at.cursor % columns, count - 1);
    } else if (to >= count) {
        to = at.cursor / columns == all - 1 ? at.cursor : count - 1;
    }
    if (to >= 0) at.cursor = to;
    at.first = std::clamp(at.first, 0, std::max(0, all - lines));
    at.first = std::clamp(at.first, std::max(0, at.cursor / columns - lines + 1), at.cursor / columns);
    return at;
}

std::vector<int> choose(const std::vector<Mod>& mods, Type type, Sort sort, std::string_view search) {
    std::vector<std::string> words;
    const std::string wanted = folded(search);
    for (size_t at = 0; at < wanted.size();) {
        const size_t from = wanted.find_first_not_of(' ', at);
        if (from == std::string::npos) break;
        at = std::min(wanted.find(' ', from), wanted.size());
        words.push_back(wanted.substr(from, at - from));
    }
    std::vector<int> out;
    std::vector<std::string> names(sort == Sort::Name ? mods.size() : 0);
    for (size_t i = 0; i < mods.size(); ++i) {
        const Mod& m = mods[i];
        if (words.empty() ? m.type != type : false) continue;
        if (!words.empty()) {
            const std::string in = folded(m.name + " " + m.author + " " + m.make);
            if (!std::all_of(words.begin(), words.end(), [&](const std::string& w) { return in.find(w) != std::string::npos; })) continue;
        }
        if (sort == Sort::Name) names[i] = folded(m.name);
        out.push_back(int(i));
    }
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) {
        const Mod &x = mods[size_t(a)], &y = mods[size_t(b)];
        switch (sort) {
        case Sort::Downloads: return x.downloads != y.downloads ? x.downloads > y.downloads : x.id > y.id;
        case Sort::Rated: return x.score != y.score ? x.score > y.score : x.id > y.id;
        case Sort::Oldest: return x.id < y.id;
        case Sort::Name: return names[size_t(a)] < names[size_t(b)];
        case Sort::Size: return x.size > y.size;
        default: return x.id > y.id;
        }
    });
    return out;
}

bool newer_version(std::string_view a, std::string_view b) {
    const Version x = read_version(a), y = read_version(b);
    if (x.number != y.number) return std::lexicographical_compare(y.number.begin(), y.number.end(), x.number.begin(), x.number.end());
    if (x.rest == y.rest) return false;
    if (x.early != y.early) return y.early;
    // The rest part by part, numbers as numbers: rc10 over rc9.
    size_t i = 0, j = 0;
    const auto part = [](const std::string& s, size_t& at) {
        const size_t from = at;
        const bool number = digit(s[at]);
        while (at < s.size() && digit(s[at]) == number) ++at;
        return std::string_view(s).substr(from, at - from);
    };
    while (i < x.rest.size() && j < y.rest.size()) {
        std::string_view p = part(x.rest, i), q = part(y.rest, j);
        if (digit(p[0]) && digit(q[0])) {
            while (p.size() > 1 && p[0] == '0') p.remove_prefix(1);
            while (q.size() > 1 && q[0] == '0') q.remove_prefix(1);
            if (p.size() != q.size()) return p.size() > q.size();
        }
        if (p != q) return p > q;
    }
    return i < x.rest.size();
}

std::string plain_text(std::string_view text, bool keep_lines) {
    std::string out;
    const auto space = [&out] {
        if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
    };
    for (size_t at = 0; at < text.size();) {
        const u32 c = next_char(text, at);
        if (c == '\n' && keep_lines) {
            while (!out.empty() && out.back() == ' ') out.pop_back();
            const size_t n = out.size();
            if (n && !(n > 1 && out[n - 1] == '\n' && out[n - 2] == '\n')) out += '\n'; // (one empty line at most)
        } else if (c <= ' ' || c == 0x7F || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x3000) space();
        else if (c < 0x80) out += char(c);
        else if (c == 0x2018 || c == 0x2019 || c == 0x2032) out += '\'';
        else if (c == 0x201C || c == 0x201D || c == 0x2033) out += '"';
        else if (c >= 0x2010 && c <= 0x2015) out += '-';
        else if (c == 0x2022 || c == 0x25CF || c == 0x25AA) out += '-';
        else if (c == 0x2026) out += "...";
        else if (c >= 0xA1 && c < 0x180) put(out, c);                                                      // Latin
        else if ((c >= 0x3001 && c < 0x3100) || (c >= 0x4E00 && c < 0xA000) || (c >= 0xFF01 && c < 0xFFA0)) put(out, c); // Japanese
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    return out;
}

std::string size_text(u64 bytes) {
    const double mb = double(bytes) / 1e6;
    char t[32];
    if (mb >= 1000) std::snprintf(t, sizeof t, "%.2f GB", mb / 1000);
    else if (mb >= 99.95) std::snprintf(t, sizeof t, "%.0f MB", mb);
    else if (mb >= 0.1) std::snprintf(t, sizeof t, "%.1f MB", mb);
    else std::snprintf(t, sizeof t, "%u KB", unsigned(std::max<u64>(1, (bytes + 500) / 1000)));
    return t;
}

std::string count_text(int count) {
    std::string s = std::to_string(std::max(count, 0));
    for (int at = int(s.size()) - 3; at > 0; at -= 3) s.insert(size_t(at), ",");
    return s;
}

std::string votes_text(int votes) { return count_text(votes) + (votes == 1 ? " vote" : " votes"); }
std::string stars_text(float stars) {
    const int half = int(std::lround(stars * 2));
    return std::to_string(half / 2) + (half % 2 ? ".5" : "");
}

std::optional<PictureSize> jpeg_size(ByteSpan f) {
    if (f.size() < 4 || f[0] != 0xFF || f[1] != 0xD8) return std::nullopt;
    for (size_t at = 2; at + 9 < f.size();) {
        if (f[at] != 0xFF) return std::nullopt;
        const u8 mark = f[at + 1];
        if (mark == 0xFF) {
            ++at;
            continue;
        }
        if (mark >= 0xC0 && mark <= 0xCF && mark != 0xC4 && mark != 0xC8 && mark != 0xCC)
            return PictureSize{f[at + 7] << 8 | f[at + 8], f[at + 5] << 8 | f[at + 6]};
        at += 2 + size_t(f[at + 2] << 8 | f[at + 3]);
    }
    return std::nullopt;
}

void shrink(std::vector<u32>& rgba, int& width, int& height, int side) {
    const int longest = std::max(width, height);
    if (longest <= side || side < 1 || rgba.size() < size_t(width) * size_t(height)) return;
    const int w = std::max(1, int(s64(width) * side / longest)), h = std::max(1, int(s64(height) * side / longest));
    std::vector<u32> out(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y) {
        const int y0 = int(s64(y) * height / h), y1 = std::max(y0 + 1, int(s64(y + 1) * height / h));
        for (int x = 0; x < w; ++x) {
            const int x0 = int(s64(x) * width / w), x1 = std::max(x0 + 1, int(s64(x + 1) * width / w));
            u32 sum[4] = {};
            for (int sy = y0; sy < y1; ++sy)
                for (int sx = x0; sx < x1; ++sx) {
                    const u32 c = rgba[size_t(sy) * size_t(width) + size_t(sx)];
                    for (int k = 0; k < 4; ++k) sum[k] += c >> (8 * k) & 255;
                }
            const u32 n = u32(y1 - y0) * u32(x1 - x0);
            out[size_t(y) * size_t(w) + size_t(x)] = (sum[0] / n) | (sum[1] / n) << 8 | (sum[2] / n) << 16 | (sum[3] / n) << 24;
        }
    }
    rgba = std::move(out), width = w, height = h;
}

} // namespace gt4r::store
