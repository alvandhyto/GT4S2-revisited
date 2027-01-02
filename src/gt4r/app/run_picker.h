#pragma once

// Where a point-to-point race starts and finishes, chosen on a map of the course. The map is drawn from the road's own
// checkpoints, turned as the race display's course map is, so a mod's course has one as well. A course's other direction is its
// own course on the disc ("r_<label>"): the choice is there only when that course is.

#include "gt4r/app/app.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gt4r {

// Places as fractions of the course's length from its start line, 0 .. 1.
struct RaceRun {
    std::string course;
    float start = 0, finish = 0.5f;
};

// A course's road seen from above.
struct RoadLine {
    struct Point {
        float x = 0, y = 0; // as on the course map, y down
        float wx = 0, wz = 0;
        float at = 0; // the fraction of the length
    };
    std::vector<Point> points;
    float length_m = 0;
    bool open = false;      // from one place to another: no lap
    bool clockwise = false; // the way it is driven, seen from above

    bool valid() const { return points.size() >= 2 && length_m > 0; }
    Point place(float at) const;
    float nearest_world(float wx, float wz) const;
    // The run's metres, over the line on a lap.
    float run_m(float start, float finish) const;
    static RoadLine read(App& app, const std::string& course);
};

// The course driven the other way round; empty when the game has none.
std::string other_direction(App& app, const std::string& course);
// Whether a race from point to point can be held there (the course has a road with a distance along it).
bool can_run(App& app, const std::string& course);
// Whether the course is a mod's open road (`open = yes`): every race on it is one run.
bool open_road(App& app, const std::string& course);
// The run a course starts with: an open road's own start and finish (its end less a run-off where its INI names none), else
// the first half of the lap. Its start is -1 when the road cannot be read.
RaceRun first_run(App& app, const std::string& course);
// "1.24 km"
std::string run_distance(float metres);

std::unique_ptr<Screen> make_run_picker(App& app, std::string origin, std::function<std::string(const std::string&)> course_name, RaceRun now, std::function<void(const RaceRun&)> chosen);

} // namespace gt4r
