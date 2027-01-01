#include "gt4r/net/car_specs.h"

#include "gt4r/formats/db/car_parts.h"
#include "gt4r/net/psp_cars.h"

#include "net/protocol.h"

#include <algorithm>
#include <cstring>

namespace gt4r::net {

namespace {

constexpr char kMagic[8] = {'G', 'T', '4', 'R', 'S', 'P', 'C', '1'};
constexpr size_t kMostRows = 256, kMostRow = 512;

struct SpecTable {
    const char *name, *prefix; // its rows' labels: the prefix, the car's label, then "_a", "_b" ... for a part's makes
};
constexpr SpecTable kTables[] = {
    {"CHASSIS", "ch_"}, {"ENGINE", "en_"}, {"GEAR", "ge_"}, {"RACINGMODIFY", "rm_"}, {"DEFAULT_PARTS", "df_pt_"},
};
constexpr size_t kEngineTexts = 0x18; // (six numbers of the disc's texts)

// Whether `label` is a row of `table` of one of the cars.
bool spec_row(std::string_view table, std::string_view label) {
    for (const SpecTable& t : kTables) {
        if (table != t.name || label.substr(0, std::strlen(t.prefix)) != t.prefix) continue;
        label.remove_prefix(std::strlen(t.prefix));
        if (lm_only_car(label)) return true;
        const size_t n = label.size();
        return n > 2 && label[n - 2] == '_' && label[n - 1] >= 'a' && label[n - 1] <= 'z' && lm_only_car(label.substr(0, n - 2));
    }
    return false;
}

} // namespace

Bytes CarSpecs::serialize() const {
    gt3r::net::Writer w;
    w.bytes(ByteSpan(reinterpret_cast<const u8*>(kMagic), sizeof kMagic));
    w.u16_(u16(rows.size()));
    for (const Row& r : rows) w.str(r.table), w.str(r.label), w.u16_(u16(r.bytes.size())), w.bytes(r.bytes);
    return w.data;
}

std::optional<CarSpecs> CarSpecs::parse(ByteSpan data, std::string* error) {
    const auto fail = [&](const char* why) -> std::optional<CarSpecs> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (data.size() < sizeof kMagic || std::memcmp(data.data(), kMagic, sizeof kMagic) != 0) return fail("not cars' specifications");
    gt3r::net::Reader r(data.subspan(sizeof kMagic));
    CarSpecs out;
    const size_t n = r.u16_();
    if (n > kMostRows) return fail("too many rows");
    for (size_t i = 0; i < n; ++i) {
        Row row;
        row.table = r.str(), row.label = r.str();
        const size_t size = r.u16_();
        if (!r.ok() || size > kMostRow) return fail("a row that does not read");
        const ByteSpan b = r.bytes(size);
        if (!r.ok()) return fail("cut short");
        row.bytes.assign(b.begin(), b.end());
        out.rows.push_back(std::move(row));
    }
    if (out.rows.empty() || r.remaining() > 0) return fail("not of its length");
    return out;
}

CarSpecs collect_car_specs(db::SpecDb& db) {
    CarSpecs out;
    for (const SpecTable& t : kTables) {
        const db::Table* table = db.table(t.name);
        const db::Labels* labels = db.labels(t.name);
        if (!table || !labels) continue;
        for (const auto& [label, id] : labels->entries) {
            if (!spec_row(t.name, label)) continue;
            if (const ByteSpan row = table->row(id); !row.empty()) out.rows.push_back({t.name, label, Bytes(row.begin(), row.end())});
        }
    }
    return out;
}

std::optional<db::RowOverrides> fit_car_specs(const CarSpecs& specs, db::SpecDb& db, std::string* error) {
    const auto fail = [&](const CarSpecs::Row& r, const char* why) -> std::optional<db::RowOverrides> {
        if (error) *error = r.table + " " + r.label + ": " + why;
        return std::nullopt;
    };
    db::RowOverrides out;
    for (const CarSpecs::Row& r : specs.rows) {
        if (!spec_row(r.table, r.label)) return fail(r, "not a row of these cars");
        const db::Table* table = db.table(r.table);
        const db::Labels* labels = db.labels(r.table);
        if (!table || !labels) return fail(r, "no such table");
        const std::optional<u32> id = labels->id(r.label);
        if (!id) continue;
        const ByteSpan ours = table->row(*id);
        if (ours.size() != r.bytes.size()) return fail(r, "not of the row's size");
        Bytes row = r.bytes;
        if (r.table == "ENGINE") {
            if (row.size() < 0x71 || row[0x54] < 2 || row[0x54] > 24) return fail(r, "no torque curve");
            std::copy_n(ours.begin(), kEngineTexts, row.begin());
        } else if (r.table == "GEAR") {
            if (row.size() < 0x2D || row[0x24] < 1 || row[0x24] > 7) return fail(r, "no gearbox");
        } else if (r.table == "DEFAULT_PARTS") {
            for (size_t at = 0; at + 8 <= row.size(); at += 8) {
                if (std::equal(row.begin() + std::ptrdiff_t(at), row.begin() + std::ptrdiff_t(at + 8), ours.begin() + std::ptrdiff_t(at))) continue;
                const u32 part = gt3r::rd32(row, at), of = gt3r::rd32(row, at + 4);
                if (of != gt3r::rd32(ours, at + 4) || db::part_row(db, of, part).empty()) return fail(r, "a part this disc does not have");
            }
        }
        out[r.table][*id] = std::move(row);
    }
    return out;
}

} // namespace gt4r::net
