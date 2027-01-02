#pragma once

// The host's specifications of the cars only LM Restoration changes (net/psp_cars.h, lm_only_car): the rows of the host's disc a
// car is built of, sent to the players whose disc has another make of them, who build those cars from the host's rows while they
// are in its lobby. They come from the player's own disc as the lobby opens; none is in this program. What they change is the
// chassis, the engine, the gearboxes, the race modification and the parts as sold; everything else is alike on every Spec II disc.

#include "gt4r/formats/db/specdb.h"

#include <optional>
#include <string>
#include <vector>

namespace gt4r::net {

struct CarSpecs {
    struct Row {
        std::string table, label;
        Bytes bytes;
    };
    std::vector<Row> rows;

    Bytes serialize() const;
    static std::optional<CarSpecs> parse(ByteSpan data, std::string* error = nullptr);
};

// Those rows of a disc.
CarSpecs collect_car_specs(db::SpecDb& db);
// The rows as `db` takes them (SpecDb::set_rows), checked first, as they come from another player: only those cars' rows, of the
// tables' sizes, naming parts `db` has. An engine keeps the texts of this disc (their numbers are each disc's own). A row whose
// label `db` lacks is left out: no car as sold, and no part a garage takes, is one.
std::optional<db::RowOverrides> fit_car_specs(const CarSpecs& specs, db::SpecDb& db, std::string* error = nullptr);

} // namespace gt4r::net
