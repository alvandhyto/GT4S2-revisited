#pragma once
// A controller that has just connected can report buttons, triggers and directions nobody presses (an Xbox pad back on Bluetooth),
// so the menus take nothing from the controllers for a moment, and then until they are at rest.

#include "input/virtual_pad.h"

namespace gt4r {

class NewPad {
public:
    void connected() { wait_ = kWait, most_ = kMost; }
    // What the menus get of `pad`.
    gt3r::PadState filter(const gt3r::PadState& pad, double dt) {
        if (most_ <= 0) return pad;
        wait_ -= dt, most_ -= dt;
        if (most_ <= 0 || (wait_ <= 0 && at_rest(pad))) { // (not for ever: a stick can stand off its middle)
            most_ = 0;
            return pad;
        }
        gt3r::PadState none;
        none.connected = pad.connected;
        return none;
    }

private:
    static constexpr double kWait = 1, kMost = 3; // seconds
    static bool at_rest(const gt3r::PadState& pad) {
        const auto middle = [&pad](gt3r::PadAxis a) { return pad.axis(a) >= 50 && pad.axis(a) <= 205; }; // (MenuInput's directions)
        return pad.buttons == 0 && middle(gt3r::PadAxis::LX) && middle(gt3r::PadAxis::LY);
    }
    double wait_ = 0, most_ = 0;
};

} // namespace gt4r
