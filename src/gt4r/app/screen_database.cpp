// The Revisited catalog uses each disc's own units, parts and event rules.
// The data is read in the background and each sheet is populated on demand.

#include "gt4r/app/app.h"
#include "app/vehicle_catalog.h"
#include "gt4r/app/car_preview3d.h"
#include "gt4r/formats/db/car_export.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/app/page.h"
#include "gt4r/app/rspec_face.h"
#include "gt4r/menu/car_database.h"
#include "gt4r/menu/project.h"
#include "gt4r/script/vm.h"

#include "base/log.h"
#include "game/data/wheel_export.h"
#include "vfs/mod_wheels.h"
#include "formats/tex1.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <future>
#include <map>
#include <memory>

namespace gt4r {

namespace {

using gt3r::VehicleCatalog;
using gt3r::VehicleSheet;
using menu::CarDatabase;
using Result = VehicleCatalog::Result;

class DatabaseScreen : public Screen {
public:
    explicit DatabaseScreen(App& app) {
        // The database is read on a worker (Gran Turismo mode's scripts start behind it): the page says so meanwhile.
        menu::RuntimeConfig config;
        gt3r::Vfs* vfs = app.vfs();
        config.list = [vfs](const std::string& folder) { return vfs->list_dir(folder); };
        if (Disc* disc = app.disc()) {
            config.program_image = [disc] { return disc->program_image(); };
            config.region = disc->info().region, config.product = disc->info().product;
            config.specii = disc->info().specii;
            prologue_ = disc->info().game == Game::Prologue;
        }
        if (const std::vector<std::string> languages = menu::project_languages(config.list, prologue_ ? "prologue" : "boot"); !languages.empty()) {
            config.language = languages[0];
            if (Disc* disc = app.disc(); disc && std::find(languages.begin(), languages.end(), disc->info().language) != languages.end())
                config.language = disc->info().language;
        }
        auto read = [vfs](const std::string& path) { return vfs->read(path); };
        loading_ = std::async(std::launch::async, [read, config]() -> std::unique_ptr<CarDatabase> { return std::make_unique<CarDatabase>(read, config); });
    }

    bool landscape_ui() const override { return !NativePage::on(); }
    bool follows_aspect() const override { return NativePage::on(); }
    bool holds_dynamic_resolution() const override { return NativePage::on(); }
    void on_event(App&, const SDL_Event& e) override {
        if (!NativePage::on()) view_.event(e);
    }

    void update(App& app, double dt) override {
        NativePage::ready(app);
        if (!cdb_ && loading_.valid() && loading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                cdb_ = loading_.get();
                view_.error = cdb_->error();
                std::vector<gt3r::VehicleRecord> rows;
                for (const auto& c : cdb_->cars())
                    rows.push_back({rows.size(), c.maker, c.name, c.year, c.power, c.weight, c.price,
                                    c.for_sale ? cdb_->credits(c.price) : "Not for sale"});
                view_.load(std::move(rows), prologue_ ? VehicleCatalog::Edition::Prologue : VehicleCatalog::Edition::Cars,
                           cdb_->power_unit());
                if (prologue_) sort_ = Sort::Name;
                error_ = cdb_->error();
                sort();
            } catch (const std::exception& e) {
                view_.error = error_ = std::string("Could not read the car database. ") + e.what();
                LOG_WARN("Car database: %s", e.what());
            }
        }
        if (NativePage::on()) return native(app, dt);
        const auto action = view_.update(app.window(), app.menu(), app.pointer(), dt);
        if (action == Result::Back) return app.pop();
        if (!view_.source()) return;
        if (action == Result::Export && can_export(app)) export_car(app);
        if (action == Result::Wheels) toggle_stock_wheels(app);
    }

    void render(App& app, Ui& ui) override {
        if (NativePage::on()) return native_.render(app, ui);
        view_.busy = loading_.valid();
        view_.actions.clear();
        if (view_.source()) {
            if (can_export(app)) view_.actions.push_back({Result::Export, "Export car"});
            if (const auto& w = stock_wheels(app); !w.rim.empty())
                view_.actions.push_back({Result::Wheels, w.exported ? "Remove wheels from shop" : "Export wheels to shop"});
            if (shown_ != view_.source() || tab_ != view_.tab()) {
                shown_ = view_.source();
                tab_ = view_.tab();
                build_sheet();
            }
        }
        view_.draw(ui, sheet_, &app.overlays);
    }

private:
    bool prologue_ = false;
    std::future<std::unique_ptr<CarDatabase>> loading_;
    std::unique_ptr<CarDatabase> cdb_;
    VehicleCatalog view_;
    VehicleSheet sheet_;
    std::optional<size_t> shown_;
    VehicleCatalog::Tab tab_ = VehicleCatalog::Tab::Specs;
    const CarDatabase::Car& car() const { return NativePage::on() ? car_at(sel_) : cdb_->cars()[*view_.source()]; }

    // For the game's own page: the cars in order, and the one chosen with what is known of it.
    std::string error_, status_;
    std::vector<size_t> order_;
    int sel_ = 0;
    enum class Sort { Maker, Name, Power, Price, Year, Count };
    Sort sort_ = Sort::Maker;
    enum PageTab { kSpecs, kCurve, kParts, kEvents, kTabs };
    int page_tab_ = kSpecs;
    bool in_panel_ = false;
    CarIcon picture_;
    CarPreview3D preview_;
    // What a car shows, worked out when first shown.
    struct Details {
        std::vector<CarDatabase::Row> specs;
        std::optional<CarDatabase::Curve> curve;
        bool curve_read = false;
        std::vector<CarDatabase::PartKind> parts;
        bool parts_read = false, parts_failed = false;
        std::vector<CarDatabase::Event> events;
        bool events_read = false;
    };
    std::map<std::string, Details> details_;

    const CarDatabase::Car& car_at(int i) const { return cdb_->cars()[order_[size_t(i)]]; }
    static const char* sort_name(Sort s) {
        static const char* const kNames[] = {"maker", "name", "power", "price", "year"};
        return kNames[int(s)];
    }
    void next_sort() {
        // (Prologue's database has no makers, prices or years: its cars by name or by power.)
        if (prologue_) sort_ = sort_ == Sort::Name ? Sort::Power : Sort::Name;
        else sort_ = Sort((int(sort_) + 1) % int(Sort::Count));
        sort();
    }
    void sort() {
        if (!cdb_) return;
        const std::string keep = order_.empty() ? std::string() : car_at(sel_).label;
        const auto& cars = cdb_->cars();
        if (order_.size() != cars.size()) {
            order_.clear();
            for (size_t i = 0; i < cars.size(); ++i) order_.push_back(i);
        }
        std::stable_sort(order_.begin(), order_.end(), [&](size_t a, size_t b) {
            const CarDatabase::Car& x = cars[a];
            const CarDatabase::Car& y = cars[b];
            switch (sort_) {
            case Sort::Power: if (x.power != y.power) return x.power > y.power; break;
            case Sort::Price: if (x.price != y.price) return x.price > y.price; break;
            case Sort::Year: if (x.year != y.year) return x.year < y.year; break;
            case Sort::Maker: if (x.maker != y.maker) return x.maker < y.maker; break;
            default: break;
            }
            return x.name < y.name;
        });
        int at = 0;
        for (size_t i = 0; i < order_.size(); ++i)
            if (car_at(int(i)).label == keep) at = int(i);
        choose(at);
    }
    void choose(int i) {
        if (i != sel_) status_.clear();
        sel_ = std::clamp(i, 0, std::max(0, int(order_.size()) - 1));
    }
    Details& details(const std::string& label) {
        Details& d = details_[label];
        if (d.specs.empty()) d.specs = cdb_->specs(label);
        return d;
    }
    // The tune shop's scripts tell the parts: on a disc whose scripts fail there, the page says so.
    void read_parts(Details& d, const std::string& label) {
        if (std::exchange(d.parts_read, true)) return;
        try {
            d.parts = cdb_->upgrades(label);
        } catch (const script::ScriptError& e) {
            LOG_WARN("Car database: the parts of %s cannot be read: %s", label.c_str(), e.what());
            d.parts_failed = true;
        }
    }
    static const char* no_parts(const Details& d) {
        return d.parts_failed ? "The tune shop's parts cannot be read from this disc." : "No tune shop sells parts for this car.";
    }


    // Whether the car shown can be exported as a mod (a disc car of a Gran Turismo 4 disc).
    bool can_export(App& app) {
        if (prologue_ || !app.disc()) return false;
        db::SpecDb* sdb = app.db();
        return sdb && !sdb->prologue() && !sdb->mod_cars().def(car().label);
    }
    // The car shown written whole as a mod (formats/db/car_export.h), mods/cars_<disc>/, for the player's other discs: off on
    // this one (which has the car).
    void export_car(App& app) {
        db::SpecDb* sdb = app.db();
        const Disc* disc = app.disc();
        const std::string key = disc->info().key, mod = db::export_mod_id(key);
        const std::string source = !disc->info().description.empty() ? disc->info().description : disc->info().serial;
        gt3r::Vfs* vfs = app.vfs();
        std::string why;
        const std::optional<db::CarExport> ex = db::export_car(*sdb, [vfs](const std::string& path) { return vfs->read(path); }, car().label,
                                                               app.mods_dir() + "/" + mod, key, source, &why);
        status_ = ex ? "Exported to mods/" + mod + " (for your other discs)" : "Not exported: " + why;
        view_.status = status_;
        if (!ex) return;
        LOG_INFO("Car database: %s exported to %s (%zu files)", car().label.c_str(), mod.c_str(), ex->files.size());
        app.rescan_mods();
        app.set_mod_enabled(mod, false);
        wheels_.clear();
    }

    // A car's stock wheels at this disc's wheel shop: its rim (the wheel set named as its model, wheel/lod/<model>), whether
    // the disc's stock wheels mod sells it, and whether that mod is on.
    struct StockWheels {
        std::string rim;
        bool exported = false, on = true;
    };
    std::map<std::string, StockWheels> wheels_; // by car (forgotten when the mods change)
    const StockWheels& stock_wheels(App& app) {
        const CarDatabase::Car& c = car();
        auto it = wheels_.find(c.label);
        if (it == wheels_.end()) it = wheels_.emplace(c.label, read_stock_wheels(app, c)).first;
        return it->second;
    }
    StockWheels read_stock_wheels(App& app, const CarDatabase::Car& c) const {
        StockWheels w;
        db::SpecDb* sdb = app.db();
        if (prologue_ || !app.vfs() || !sdb || sdb->prologue() || sdb->mod_cars().def(c.label)) return w;
        if (c.model.empty() || !gt3r::data::can_export_stock_wheel(*app.vfs(), c.model)) return w;
        w.rim = c.model;
        const std::string mod = gt3r::data::stock_wheels_mod_id(app.vfs()->disc_key());
        w.exported = gt3r::data::stock_wheel_exported(app.mods_dir() + "/" + mod, w.rim);
        for (const gt3r::ModInfo& m : app.vfs()->mods())
            if (m.id == mod) w.on = m.active();
        return w;
    }
    // The wheel shop's maker for a car's stock wheels: its maker, else its name.
    std::string wheel_maker(const CarDatabase::Car& c) const { return gt3r::wheel_brand_key(c.maker).empty() ? c.name : c.maker; }
    // Puts the shown car's stock wheels into this disc's wheel shop (mods/wheels_<disc>/), or takes them out.
    void toggle_stock_wheels(App& app) {
        const StockWheels w = stock_wheels(app);
        if (w.rim.empty()) return;
        const CarDatabase::Car& c = car();
        const Disc* disc = app.disc();
        const std::string key = app.vfs()->disc_key(), mod = gt3r::data::stock_wheels_mod_id(key);
        const std::string dir = app.mods_dir() + "/" + mod;
        const std::string source = disc && !disc->info().description.empty() ? disc->info().description : disc ? disc->info().serial : key;
        std::string err;
        bool ok = false;
        if (w.exported) {
            ok = gt3r::data::remove_stock_wheel(dir, w.rim, &err);
            status_ = ok ? "Stock wheels taken out of the wheel shop" : "Could not take them out: " + err;
        } else {
            ok = gt3r::data::export_stock_wheel(dir, key, source, w.rim, wheel_maker(c), c.name, &err);
            status_ = ok ? "Stock wheels sold at the wheel shop (Today's Specials)" : "Could not add them: " + err;
        }
        if (ok) LOG_INFO("Car database: %s's stock wheels %s (%s)", c.label.c_str(), w.exported ? "taken out" : "exported", mod.c_str());
        app.rescan_mods();
        wheels_.clear();
        if (ok && !w.exported && !stock_wheels(app).on) status_ += "; turn on " + mod + " in Mods";
        view_.status = status_;
    }
    void specifications(const std::string& label) {
        using gt3r::catalog_unit;
        // The dealer and the additional database fields describe the same car.
        // Group them by system here, keeping the game's units and precision.
        const auto rows = cdb_->specs(label);
        const auto group = [&](const char* title, std::initializer_list<const char*> fields) {
            bool started = false;
            for (const auto* field : fields) {
                const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return !r.heading && r.label == field; });
                if (it == rows.end() || it->value.empty()) continue;
                if (!started) sheet_.heading(title);
                started = true;
                std::string name = it->label, value = it->value;
                if (name == "Type") std::replace(value.begin(), value.end(), ':', ' ');
                if (name == "Displacement") value = catalog_unit(value, "cc");
                if (name == "Power" || name == "Torque") {
                    value = catalog_unit(value, name == "Power" ? cdb_->power_unit() : cdb_->torque_unit());
                    if (const auto i = value.rfind('/'); i != std::string::npos) value.replace(i, 1, " at ");
                    value = catalog_unit(value, "rpm");
                }
                if (name == "Rev limit") value = catalog_unit(value, "rpm");
                if (name == "Dimensions") {
                    name = "L / W / H";
                    for (size_t pos = 0; (pos = value.find('x', pos)) != std::string::npos; pos += 3)
                        value.replace(pos, 1, " x ");
                    value += " mm";
                }
                if (name == "Tread F / R" || name == "Wheelbase") value = catalog_unit(value, "mm");
                if (name == "Weight on the front") name = "Front weight";
                if (name == "Weight / power") value = catalog_unit(value, "kg");
                if (name == "Tires, front") name = "Front tires";
                if (name == "Tires, rear") name = "Rear tires";
                sheet_.row(std::move(name), std::move(value));
            }
        };
        group("Engine", {"Type", "Aspiration", "Displacement", "Power", "Torque", "Rev limit"});
        group("Drivetrain", {"Gearbox", "Ratios"});
        group("Chassis", {"Dimensions", "Wheelbase", "Tread F / R", "Weight on the front", "Weight / power", "Tires, front", "Tires, rear"});
        group("Model", {"Category", "List price"});
    }
    void build_sheet() {
        const auto& c = car();
        sheet_ = {};
        sheet_.origin = c.maker;
        if (c.year) sheet_.origin += "   " + std::to_string(c.year);
        if (!c.country.empty()) sheet_.origin += "   " + c.country;
        if (!prologue_) sheet_.price = c.for_sale ? cdb_->credits(c.price) : "Not for sale";
        sheet_.measures = {c.power ? std::to_string(c.power) + " " + cdb_->power_unit() : "-",
                           c.weight ? std::to_string(c.weight) + " kg" : "-", c.drivetrain};
        switch (tab_) {
        case VehicleCatalog::Tab::Specs:
            specifications(c.label);
            break;
        case VehicleCatalog::Tab::Power: {
            const auto cv = cdb_->curve(c.label);
            if (!cv || cv->rpm.size() < 2) return sheet_.note("No engine curve for this car.");
            auto& graph = sheet_.curve.emplace();
            graph.rpm.assign(cv->rpm.begin(), cv->rpm.end());
            graph.limit = float(cv->rev_limit);
            graph.power = cv->power;
            graph.torque = cv->torque;
            graph.power_unit = cv->power_unit;
            graph.torque_unit = cv->torque_unit;
            auto peak = [&](const char* label, float value, const std::string& unit, int rpm, int decimals) {
                char text[96];
                std::snprintf(text, sizeof text, "%.*f %s", decimals, double(value), unit.c_str());
                sheet_.row(label, std::string(text) + (rpm > 0 ? " at " + std::to_string(rpm) + " rpm" : ""));
            };
            peak("Peak power", cv->peak_power, cv->power_unit, cv->power_rpm, 1);
            peak("Peak torque", cv->peak_torque, cv->torque_unit, cv->torque_rpm, 2);
            sheet_.row("Rev limit", std::to_string(cv->rev_limit) + " rpm");
            break;
        }
        case VehicleCatalog::Tab::Parts: {
            std::string group;
            for (const auto& kind : cdb_->upgrades(c.label)) {
                if (kind.group != group) sheet_.heading(group = kind.group);
                for (const auto& part : kind.parts)
                    sheet_.row(part.name, part.stock ? "Stock" : part.price > 0 ? cdb_->credits(part.price) : "Free");
            }
            if (sheet_.empty()) sheet_.note("No tuning parts for this car.");
            break;
        }
        case VehicleCatalog::Tab::Events: {
            const auto events = cdb_->events(c.label);
            const auto count = std::count_if(events.begin(), events.end(), [](const auto& e) { return e.allowed; });
            sheet_.row("Eligible as sold", std::to_string(count) + " of " + std::to_string(events.size()));
            std::string hall;
            for (const auto& e : events) {
                if (e.hall != hall) sheet_.heading(hall = e.hall);
                const std::string name = e.level.empty() ? e.name : e.name + "   " + e.level;
                sheet_.row(name, e.allowed ? "Eligible" : "Restricted", e.allowed ? VehicleSheet::Kind::Good : VehicleSheet::Kind::Bad);
                if (!e.allowed)
                    for (const auto& rule : e.rules)
                        if (rule.bad) sheet_.row(rule.label, rule.value, VehicleSheet::Kind::Rule);
            }
            break;
        }
        }
    }

    // ---- On the game's own page (app/rspec_face.h): the cars, and a car's details on a page of its own ----
    NativePage native_;
    PageRows cars_, facts_[4];

    void native(App& app, double dt) {
        NativePage::Look l;
        l.title = "Car Database", l.message = status_;
        PageRows none;
        if (!cdb_ || order_.empty()) {
            l.place = "database/none", l.window = "Every car of this disc";
            if (!error_.empty()) l.empty = error_;
            else if (!cdb_) l.work = "Reading the car database";
            else l.empty = "This disc has no cars.";
            if (native_.update(app, dt, l, none).back) app.pop();
            return;
        }
        const CarDatabase::Car& c = car_at(sel_);
        const bool exports = can_export(app);
        const StockWheels wheels = stock_wheels(app);
        std::string sub = c.maker;
        if (c.year > 0) sub += (sub.empty() ? "" : "   ") + std::to_string(c.year);
        if (!c.country.empty()) sub += "   " + c.country;
        NativePage::Did did;
        if (!in_panel_) {
            l.place = "database/cars";
            l.side = std::to_string(order_.size()) + " cars" + (cdb_->power_unit().empty() ? std::string() : ", " + cdb_->power_unit() + " and " + cdb_->torque_unit());
            l.window = std::string("In order of ") + sort_name(sort_);
            cars_.rows.clear();
            cars_.rows.reserve(order_.size());
            for (int i = 0; i < int(order_.size()); ++i) {
                const CarDatabase::Car& k = car_at(i);
                cars_.action(k.name, sort_value(k), "details", [this] { in_panel_ = true; });
                cars_.rows.back().other = [this] { next_sort(); }, cars_.rows.back().other_hint = "order";
            }
            cars_.selected = sel_;
            l.aside.shown = true, l.aside.name = c.name;
            l.aside.lines = {sub, (c.power ? std::to_string(c.power) + cdb_->power_unit() : std::string("--")) + "   " + (c.weight ? std::to_string(c.weight) + "kg" : std::string("--")) + "   " + c.drivetrain,
                             prologue_ ? std::string() : c.for_sale ? cdb_->credits(c.price) : std::string("Not for sale")};
            l.paint = [this, label = c.label](App& a, Ui&, const std::string& place, const gt3r::UiRect& r) {
                if (place != "aside" || preview_.draw(a, label, 0, {r.x, r.y, r.w, r.h})) return;
                const float h = std::min(r.h, r.w * 0.6f) * 0.8f;
                (void)picture_.draw_scaled(a, label, r.x + (r.w - h * 5 / 3) / 2, r.y + (r.h - h) / 2, h);
            };
            l.help = c.name + ".   Start: export the car as a mod for your other discs.   Select: its stock wheels at this disc's wheel shop.";
            actions(l, exports, wheels);
            const size_t count = order_.size();
            did = native_.update(app, dt, l, cars_);
            if (order_.size() == count && !did.changed && cars_.selected >= 0) choose(cars_.selected);
            if (did.back) return app.pop();
        } else {
            static const char* const kNames[] = {"Specifications", "Power & torque", "Tune shop parts", "Events"};
            for (int t = 0; t < (prologue_ ? kParts : kTabs); ++t) l.tabs.push_back(kNames[t]);
            l.place = "database/" + c.label, l.tab = page_tab_, l.side = sub, l.window = c.name, l.car = c.label;
            PageRows& rows = facts_[page_tab_];
            rows.rows.clear();
            fill(rows, c, details(c.label), l);
            if (rows.selected < 0) rows.selected = 0;
            actions(l, exports, wheels);
            did = native_.update(app, dt, l, rows);
            if (did.tab >= 0 && did.tab < int(l.tabs.size())) page_tab_ = did.tab;
            if (did.back) {
                in_panel_ = false;
                for (PageRows& r : facts_) r.selected = 0;
            }
        }
        if (did.start && exports) export_car(app);
        if (did.select) toggle_stock_wheels(app);
    }
    static void actions(NativePage::Look& l, bool exports, const StockWheels& w) {
        if (exports) l.hints.emplace_back("{Start}", "export car");
        if (!w.rim.empty()) l.hints.emplace_back("{Select}", w.exported ? "wheels off the shop" : "wheels to the shop");
    }
    std::string sort_value(const CarDatabase::Car& c) const {
        switch (sort_) {
        case Sort::Power: return c.power ? std::to_string(c.power) + cdb_->power_unit() : "--";
        case Sort::Price: return c.for_sale ? cdb_->credits(c.price) : "not sold";
        case Sort::Year: return c.year > 0 ? std::to_string(c.year) : "--";
        default: return !c.maker.empty() ? c.maker : c.power ? std::to_string(c.power) + cdb_->power_unit() : std::string();
        }
    }
    void fill(PageRows& rows, const CarDatabase::Car& c, Details& d, NativePage::Look& l) {
        if (page_tab_ == kSpecs) {
            for (const CarDatabase::Row& r : d.specs) r.heading ? rows.heading(r.label) : rows.info(r.label, r.value);
        } else if (page_tab_ == kCurve) {
            if (!d.curve_read) d.curve = cdb_->curve(c.label), d.curve_read = true;
            if (!d.curve || d.curve->rpm.size() < 2) return void(l.empty = "This car has no engine curve.");
            const CarDatabase::Curve& cv = *d.curve;
            const auto peak = [&](const char* what, float v, const std::string& unit, int rpm, int decimals, int color) {
                char t[96];
                if (rpm > 0) std::snprintf(t, sizeof t, "%.*f %s at %d rpm", decimals, double(v), unit.c_str(), rpm);
                else std::snprintf(t, sizeof t, "%.*f %s", decimals, double(v), unit.c_str());
                rows.info(what, t).color = color;
            };
            peak("Power", cv.peak_power, cv.power_unit, cv.power_rpm, 0, 0x3C9CF0);
            peak("Torque", cv.peak_torque, cv.torque_unit, cv.torque_rpm, 2, 0xF0A05A);
            rows.info("Rev limit", std::to_string(cv.rev_limit) + " rpm");
            l.graph = true;
            l.paint = [&cv](App& a, Ui& ui, const std::string& place, const gt3r::UiRect& r) {
                if (place == "graph") graph(a, ui, cv, r);
            };
        } else if (page_tab_ == kParts) {
            read_parts(d, c.label);
            if (d.parts.empty()) l.empty = no_parts(d);
            std::string group;
            for (const CarDatabase::PartKind& k : d.parts) {
                if (k.group != group) rows.heading(group = k.group);
                for (const CarDatabase::Part& p : k.parts) rows.info(p.name, p.stock ? std::string("as sold") : p.price > 0 ? cdb_->credits(p.price) : std::string("free"));
            }
        } else {
            if (!d.events_read) d.events = cdb_->events(c.label), d.events_read = true;
            int allowed = 0;
            for (const CarDatabase::Event& e : d.events) allowed += e.allowed;
            l.window = c.name + ": as sold, it may enter " + std::to_string(allowed) + " of " + std::to_string(d.events.size()) + " events";
            std::string hall;
            for (const CarDatabase::Event& e : d.events) {
                if (e.hall != hall) rows.heading(hall = e.hall);
                std::string why;
                for (const CarDatabase::Row& r : e.rules)
                    if (!e.allowed && r.bad) why += (why.empty() ? "" : "   ") + r.label + ": " + r.value;
                PageRow& r = rows.info(e.name, (e.level.empty() ? "" : e.level + "   ") + (e.allowed ? "may enter" : "may not enter"));
                r.bad = !e.allowed, r.tag = why, r.help = e.name + (why.empty() ? std::string() : ".   " + why);
            }
        }
    }
    // The engine's curves in `r`, on the page's gray.
    static void graph(App& app, Ui& ui, const CarDatabase::Curve& cv, const gt3r::UiRect& r) {
        const float gx = r.x + 34, gy = r.y + 8, gw = r.w - 68, gh = r.h - 26;
        ui.fill(gx, gy, gw, gh, Color{34, 34, 38});
        const float rpm0 = float(cv.rpm.front()), rpm1 = float(std::max(cv.rev_limit, cv.rpm.back()));
        float pmax = 1, tmax = 1;
        for (float p : cv.power) pmax = std::max(pmax, p);
        for (float t : cv.torque) tmax = std::max(tmax, t);
        pmax *= 1.1f, tmax *= 1.1f;
        const auto px = [&](float rpm) { return gx + gw * (rpm - rpm0) / std::max(1.0f, rpm1 - rpm0); };
        const Color ink{30, 30, 34}, power{240, 156, 60}, torque{90, 160, 240};
        for (int k = int(std::ceil(rpm0 / 1000)); k * 1000 <= rpm1; ++k) {
            const float lx = px(float(k * 1000));
            ui.fill(lx, gy, 1, gh, Color{70, 70, 78});
            ui.text_center_in(lx - 10, 20, gy + gh + 4, std::to_string(k), ink);
        }
        ui.text_right(gx - 4, gy + gh + 4, "x1000", ink);
        const auto line = [&](const std::vector<float>& v, float vmax, Color col) {
            std::vector<SDL_FPoint> pts;
            for (size_t i = 0; i < v.size() && i < cv.rpm.size(); ++i) pts.push_back({px(float(cv.rpm[i])), gy + gh - gh * v[i] / vmax});
            SDL_SetRenderDrawColor(app.renderer(), col.r, col.g, col.b, 255);
            for (int o = 0; o < 3; ++o) {
                std::vector<SDL_FPoint> p = pts;
                for (SDL_FPoint& q : p) q.y += float(o) * 0.5f;
                SDL_RenderLines(app.renderer(), p.data(), int(p.size()));
            }
        };
        line(cv.torque, tmax, torque);
        line(cv.power, pmax, power);
        ui.text_right(gx - 4, gy, std::to_string(int(std::lround(pmax))), ink);
        ui.text_right(gx - 4, gy + 10, cv.power_unit, ink);
        ui.text(gx + gw + 4, gy, std::to_string(int(std::lround(tmax))), ink);
        ui.text(gx + gw + 4, gy + 10, cv.torque_unit, ink);
    }
};

} // namespace

std::unique_ptr<Screen> make_database_screen(App& app) { return std::make_unique<DatabaseScreen>(app); }

} // namespace gt4r
