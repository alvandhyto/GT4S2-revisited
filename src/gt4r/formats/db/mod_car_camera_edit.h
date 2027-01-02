#pragma once

// A camera place written into a car file's text (app/place_camera.h's "Save to car"): one `camera_<name>` line of [model],
// everything else of the file as it is, comments and line ends included.

#include "gt4r/formats/db/mod_car_cameras.h"

#include <string>
#include <string_view>

namespace gt4r::db {

// "x y z pitch fov yaw" with no digits to spare; the place alone for the in-car and chase views, which have their own angles.
std::string mod_car_camera_value(size_t i, const ModCarCamera& c);

// `text` with that place's line set: the last one of [model]'s, which is the one read; a new line at the end of the (last)
// [model] section where there is none.
std::string with_mod_car_camera(std::string_view text, size_t i, const ModCarCamera& c);

} // namespace gt4r::db
