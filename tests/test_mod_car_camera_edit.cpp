// A camera place written into a car file's text: that line alone changes, and the file reads back as placed.

#include "gt4r/formats/db/mod_car_camera_edit.h"
#include "gt4r/formats/db/mod_cars.h"
#include "test_framework.h"

#include <cmath>
#include <string>

using namespace gt4r;

namespace {
size_t camera_at(const std::string& name) {
    size_t i = 0;
    while (i < db::kModCarCameraCount && name != db::kModCarCameras[i].name) ++i;
    return i;
}
} // namespace

TEST(mod_car_camera_edit) {
    const size_t interior = camera_at("interior"), driver = camera_at("driver");
    const db::ModCarCamera c{{0.35f, 1.1f, -0.2f}, -4.5f, 62.0f, 0.0f};
    CHECK(db::mod_car_camera_value(interior, c) == "0.35 1.1 -0.2 -4.5 62 0");
    CHECK(db::mod_car_camera_value(driver, c) == "0.35 1.1 -0.2"); // (it looks by its own rules)
    CHECK(db::mod_car_camera_value(driver, {{-0.0001f, 1, 0}, {}, {}, {}}) == "0 1 0");

    // A line of its own, at the end of [model]; the rest as it was, the comments and the empty lines too.
    const std::string text = "; my car\n[car]\nname = A\n\n[model]\nfile = a.glb ; the body\n\n[dash]\nx = 1\n";
    CHECK(db::with_mod_car_camera(text, interior, c) ==
          "; my car\n[car]\nname = A\n\n[model]\nfile = a.glb ; the body\ncamera_interior = 0.35 1.1 -0.2 -4.5 62 0\n\n[dash]\nx = 1\n");

    // The line there already, its comment kept; the last one where there are two, as it is the one read. Not another section's,
    // nor one commented out.
    CHECK(db::with_mod_car_camera("[Model]\nCamera_Interior=0 1 0  ; seat\nfile = a.glb", interior, c) ==
          "[Model]\nCamera_Interior= 0.35 1.1 -0.2 -4.5 62 0  ; seat\nfile = a.glb");
    CHECK(db::with_mod_car_camera("[model]\ncamera_interior = 1 1 1\ncamera_interior = 2 2 2\n", interior, c) ==
          "[model]\ncamera_interior = 1 1 1\ncamera_interior = 0.35 1.1 -0.2 -4.5 62 0\n");
    CHECK(db::with_mod_car_camera("[x]\ncamera_driver = 9 9 9\n[model]\n; camera_driver = 8 8 8\n", driver, c) ==
          "[x]\ncamera_driver = 9 9 9\n[model]\n; camera_driver = 8 8 8\ncamera_driver = 0.35 1.1 -0.2\n");

    // Windows line ends and the mark some editors begin a file with; no [model] at all; no end to the last line.
    CHECK(db::with_mod_car_camera("\xEF\xBB\xBF[model]\r\nfile = a.glb\r\n", driver, c) ==
          "\xEF\xBB\xBF[model]\r\nfile = a.glb\r\ncamera_driver = 0.35 1.1 -0.2\r\n");
    CHECK(db::with_mod_car_camera("[car]\nname = A", driver, c) == "[car]\nname = A\n\n[model]\ncamera_driver = 0.35 1.1 -0.2\n");

    // Saved twice, the second place alone stands.
    const std::string twice = db::with_mod_car_camera(db::with_mod_car_camera(text, interior, {{1, 1, 1}, 0.0f, 50.0f, 0.0f}), interior, c);
    CHECK(twice == db::with_mod_car_camera(text, interior, c));
}
