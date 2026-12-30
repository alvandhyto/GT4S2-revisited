#pragma once

// The game's own Arcade course and car selection, run for the online lobby (docs/specs/lobby-pages.md, "The game's own pages"): a
// menu runtime of its own with the disc's arcade project, opened at its course categories or its makers. What Arcade would do with
// the choice (its settings, its race) is replaced by telling the lobby; going back from the first page closes it. Nothing of the
// player's is written: the runtime has no data folder.

#include "gt4r/app/app.h"
#include "gt4r/app/car_picker.h"
#include "gt4r/app/menu_movies.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/menu/runtime.h"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace gt4r {

class LobbyGamePages {
public:
    enum class Kind { Course, Car };
    struct Options {
        Kind kind = Kind::Course;
        PickedCar car;                        // shown first
        std::set<std::string> courses;        // the lobby's: others are not on the pages
        std::set<std::string> cars;           // those that may be chosen: the others are in no maker's list
        std::vector<std::string> favorites;   // labels
        bool garage = false;                  // a tab for the garage's cars
    };
    enum class Result { None, Cancelled, Course, Car, Garage, Lists };

    // Whether these pages may be tried on this disc ($GT4R_LOBBY_ARCADE=0: never).
    static bool wanted(App& app);

    LobbyGamePages(App& app, Options options);
    ~LobbyGamePages();
    void update(App& app, double dt, bool keys);
    void render(App& app, Ui& ui);

    Result result() const { return result_; } // None while the player is choosing
    const std::string& course() const { return course_; } // "r_" before a course's label: its reverse
    const PickedCar& car() const { return car_; }
    // The favorites as they are now: the player may have marked cars on the pages.
    const std::vector<std::string>& favorites() const;
    const std::string& error() const { return error_; } // why the pages cannot go on ("" while they can)

private:
    bool raced(const std::string& label) const;
    void hook(menu::Runtime& rt);
    void dress(menu::Runtime& rt);
    void check(App& app);

    Options o_;
    std::unique_ptr<menu::Runtime> menus_;
    std::unique_ptr<MenuMovies> movies_;
    std::unique_ptr<MenuPainter> painter_;
    Result result_ = Result::None;
    std::string course_, error_;
    PickedCar car_;
    double time_ = 0;
};

// The menus' keys (send_menu_keys), but Square a key of its own and Circle Cancel, as on the app's pages.
void send_lobby_keys(menu::Runtime& menus, const MenuInput& m);

} // namespace gt4r
