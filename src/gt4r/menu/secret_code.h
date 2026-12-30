#pragma once
// The button code that opens the R-Spec Menu on the title and Gran Turismo mode's map (app/screen_menu_viewer.cpp):
// Up, Up, Down, Down, Left, Right, Left, Right, Start. The page has the presses too, but for the last.

#include "gt4r/menu/runtime.h"

#include <array>
#include <cstddef>

namespace gt4r::menu {

class SecretCode {
public:
    // A button pressed; true with the code's last.
    bool press(Key key) {
        // (a third Up still leaves two to go on from)
        if (key != kCode[at_]) at_ = key != Key::Up ? 0 : at_ == 2 ? 2 : 1;
        else ++at_;
        if (at_ < kCode.size()) return false;
        at_ = 0;
        return true;
    }
    void reset() { at_ = 0; }

private:
    static constexpr std::array<Key, 9> kCode{Key::Up, Key::Up, Key::Down, Key::Down, Key::Left, Key::Right, Key::Left, Key::Right, Key::Start};
    size_t at_ = 0;
};

} // namespace gt4r::menu
