#pragma once

// Place camera (ours, for mod builders): a mod car's camera places moved while an offline race is held still, seen from the
// place itself. L3 in the race's pause opens it (Settings > Mod builder tools on, a car with a body of its own); the panel
// stands at the right so that the cabin stays in view. "Save to car" writes the place into the car's file ([model]
// camera_<name>); one not saved holds for this race, to be tried on the road.

#include "gt4r/app/app.h"
#include "gt4r/formats/db/mod_car_cameras.h"
#include "gt4r/race/car_visual.h"

#include <string>
#include <utility>
#include <vector>

namespace gt4r {

class PlaceCamera {
public:
    // The car has a body of its own, whose places can be moved.
    static bool possible(const race::CarVisual& v) { return v.own_camera_place(0) >= 0; }

    // Opens at the view in use (`mount`) where it is one of the places, else at the interior view, or the in-car one.
    PlaceCamera(std::string label, race::CarVisual& v, int mount, bool spec_ii);

    bool update(App& app, const gt3r::MenuInput& m, race::CarVisual& v); // false: closed
    void render(gt3r::Ui& ui, const race::CarVisual& v) const;
    int place(const race::CarVisual& v) const { return v.own_camera_place(camera()); } // the place shown

private:
    enum Row { kCamera, kSide, kHeight, kAlong, kTilt, kTurn, kLens, kSave, kReset, kDone, kRows };
    size_t camera() const { return cameras_[at_]; }
    bool row_shown(int row) const;
    void step_row(int by);
    void step_camera(int by);
    void add(race::CarVisual& v, int row, float by);
    void set(race::CarVisual& v, int row, float value);
    bool choose(App& app, race::CarVisual& v, int row); // false: done
    void save(App& app, const race::CarVisual& v);

    std::string label_;
    std::vector<size_t> cameras_; // db::kModCarCameras' indices, the driver's own views first
    size_t at_ = 0;
    int row_ = kCamera;
    int dragged_ = -1; // the slider a drag began on
    bool changed_ = false;
    std::string note_;
    mutable std::vector<std::pair<int, gt3r::UiRect>> rows_, sliders_; // as drawn last
};

} // namespace gt4r
