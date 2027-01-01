#pragma once

// Ratings as stars on the mod store's page: a row of five, filled to the half, and the box in which the player gives theirs.

#include "app/ui.h"

#include <SDL3/SDL_render.h>

#include <functional>
#include <string>

namespace gt4r {

class App;

class StarRow {
public:
    StarRow() = default;
    StarRow(const StarRow&) = delete;
    ~StarRow();
    // Five stars of `size`, one after the other from (x, y); `stars` of them filled, halves too.
    void draw(gt3r::Ui& ui, float x, float y, float size, float stars);
    static constexpr float width(float size) { return size * 5; }

private:
    SDL_Texture* texture(SDL_Renderer* r, bool large);
    SDL_Texture* small_ = nullptr;
    SDL_Texture* large_ = nullptr;
};

// The stars chosen with left and right (Cross gives them), or one of them pressed with the mouse or a finger.
class RateBox {
public:
    // `now`: the player's stars so far, 0 none. `give`: what they chose; 0 takes theirs back.
    void ask(std::string name, int now, std::function<void(int)> give);
    bool open() const { return open_; }
    void update(App& app);
    void render(gt3r::Ui& ui, StarRow& row);

private:
    void give(int stars);
    bool open_ = false, fresh_ = false;
    std::string name_;
    int had_ = 0, stars_ = 0;
    std::function<void(int)> give_;
    gt3r::UiRect box_{}, stars_at_{}, save_{}, remove_{}, cancel_{};
};

} // namespace gt4r
