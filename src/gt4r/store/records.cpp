#include "gt4r/store/records.h"

#include "formats/json.h"

#include <algorithm>

namespace gt4r::store {

using gt3r::json::Value;

std::string write_record(const Record& r) {
    Value v = Value::empty_object();
    v.set("site", Value::of_string("gtmods.site")), v.set("game", Value::of_string(kGame));
    v.set("id", Value::of_number(double(r.id))), v.set("slug", Value::of_string(r.slug)), v.set("name", Value::of_string(r.name));
    v.set("version", Value::of_string(r.version)), v.set("sha256", Value::of_string(r.sha256)), v.set("own_version", Value::of_string(r.own_version));
    return v.dump() + "\n";
}

std::optional<Record> read_record(std::string_view json) {
    try {
        const Value v = Value::parse(json);
        Record r;
        const double id = v["id"].number();
        r.id = id >= 1 && id < 9e15 ? s64(id) : 0;
        r.slug = v["slug"].string(), r.name = v["name"].string(), r.version = v["version"].string(), r.sha256 = v["sha256"].string();
        r.own_version = v["own_version"].string();
        if (v["site"].string() != "gtmods.site" || v["game"].string() != kGame || !r.id || !good_slug(r.slug) || !good_sha256(r.sha256)) return std::nullopt;
        return r;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<Installed> installed_mods(const std::vector<Folder>& folders) {
    std::vector<Installed> out;
    for (const Folder& f : folders) {
        const bool ours = f.record && f.record->own_version == f.version;
        if (ours) {
            const auto same = std::find_if(out.begin(), out.end(), [&](const Installed& i) { return i.record && i.record->slug == f.record->slug; });
            if (same != out.end()) {
                same->folders.push_back(f.id);
                same->by_hand |= f.link >= Folder::Link::Older, same->unsure |= f.link == Folder::Link::Unsure;
                // (a pack whose folders are of two versions: it counts as the older)
                if (f.record->id < same->record->id) same->record = f.record, same->version = f.record->version;
                continue;
            }
        }
        Installed i;
        i.folders = {f.id};
        i.name = ours ? f.record->name : f.name, i.version = ours ? f.record->version : f.version, i.author = f.author;
        if (ours) i.record = f.record, i.by_hand = f.link >= Folder::Link::Older, i.unsure = f.link == Folder::Link::Unsure;
        out.push_back(std::move(i));
    }
    return out;
}

bool is_update(const Mod& site, const Record& installed) {
    if (site.slug == installed.slug && !installed.id) return true;
    return site.slug == installed.slug && site.id > installed.id && site.sha256 != installed.sha256 && !newer_version(installed.version, site.version);
}

} // namespace gt4r::store
