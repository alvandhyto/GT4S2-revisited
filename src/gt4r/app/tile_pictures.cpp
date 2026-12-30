#include "gt4r/app/tile_pictures.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace gt4r::tile_pictures {

namespace {

using gt3r::u32;
constexpr float kPi = std::numbers::pi_v<float>;

struct V3 {
    float x = 0, y = 0, z = 0;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 unit(V3 a) { return a * (1 / std::max(1e-6f, std::sqrt(dot(a, a)))); }
V3 mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
float ramp(float from, float to, float v) {
    const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// Distances to solids (below 0 inside), each about its own middle; an object lies on its back, z toward who looks at it.
float box(V3 p, V3 half, float round) {
    const float x = std::fabs(p.x) - half.x + round, y = std::fabs(p.y) - half.y + round, z = std::fabs(p.z) - half.z + round;
    const float a = std::max(x, 0.0f), b = std::max(y, 0.0f), c = std::max(z, 0.0f);
    return std::sqrt(a * a + b * b + c * c) + std::min(std::max({x, y, z}), 0.0f) - round;
}
// A box whose corners seen from the front are round by `corner`, its edges by `edge`.
float slab(V3 p, V3 half, float corner, float edge) {
    const float x = std::fabs(p.x) - half.x + corner, y = std::fabs(p.y) - half.y + corner;
    const float flat = std::hypot(std::max(x, 0.0f), std::max(y, 0.0f)) + std::min(std::max(x, y), 0.0f) - corner + edge;
    const float z = std::fabs(p.z) - half.z + edge;
    return std::hypot(std::max(flat, 0.0f), std::max(z, 0.0f)) + std::min(std::max(flat, z), 0.0f) - edge;
}
float disc(V3 p, float radius, float half, float edge) {
    const float r = std::hypot(p.x, p.y) - radius + edge, z = std::fabs(p.z) - half + edge;
    return std::hypot(std::max(r, 0.0f), std::max(z, 0.0f)) + std::min(std::max(r, z), 0.0f) - edge;
}

// What a point of an object is made of.
struct Matter {
    V3 color;
    float shine = 0.4f;  // the light's own reflection
    float mirror = 0;    // the bright room's, as metal and glass show it
    float glow = 0;      // of its color whatever the light
};

struct Object {
    float (*distance)(V3);
    Matter (*matter)(V3);
    float lean, turn, roll; // degrees: its top away, its left side away, about the look
    float reach;            // no part farther than this from the middle
    float size;             // units of the tile's picture a unit
};

// --- a black keyboard ----------------------------------------------------------------------------------------------------------
constexpr float kPitchX = 5.8f, kPitchY = 5.9f;
float keys(V3 p) {
    const float row = std::clamp(std::round(p.y / kPitchY + 1.5f), 0.0f, 3.0f);
    float column = std::clamp(std::round(p.x / kPitchX), -5.0f, 5.0f), half = kPitchX / 2 - 0.55f;
    if (row == 3 && std::fabs(column) <= 2) column = 0, half += 2 * kPitchX; // the space bar
    return box({p.x - column * kPitchX, p.y - (row - 1.5f) * kPitchY, p.z - 3.0f}, {half, kPitchY / 2 - 0.55f, 1.7f}, 0.8f);
}
float keyboard(V3 p) { return std::min(slab(p, {35, 15.2f, 2.2f}, 2.6f, 1), keys(p)); }
Matter keyboard_matter(V3 p) {
    if (keys(p) < 0.12f) return {{0.20f, 0.205f, 0.225f}, 0.55f, 0.10f};
    return {{0.055f, 0.055f, 0.065f}, 0.5f, 0.12f};
}

// --- a phone on its side, a road and two thumb rings on its screen ---------------------------------------------------------------
float phone(V3 p) { return slab(p, {33, 16.5f, 2.2f}, 5, 1.1f); }
Matter phone_matter(V3 p) {
    if (p.z < 1.7f || slab({p.x, p.y, 0}, {30.6f, 14.2f, 9}, 3.2f, 0.1f) > 0) return {{0.045f, 0.045f, 0.055f}, 0.7f, 0.16f};
    V3 c = mix({0.10f, 0.26f, 0.55f}, {0.62f, 0.76f, 0.90f}, ramp(-15, -1, p.y));
    if (p.y > -1) {
        c = mix({0.17f, 0.30f, 0.13f}, {0.10f, 0.20f, 0.08f}, ramp(-1, 14, p.y));
        const float side = std::fabs(p.x) / (1.6f + (p.y + 1) * 0.95f);
        if (side < 1.12f) c = side > 0.97f ? V3{0.75f, 0.75f, 0.75f} : V3{0.24f, 0.245f, 0.26f};
        if (side < 0.055f && std::fmod(18 / (p.y + 2.2f), 1.0f) < 0.55f) c = {0.85f, 0.85f, 0.85f};
    }
    for (const float x : {-20.5f, 20.5f}) {
        const float r = std::hypot(p.x - x, p.y - 4.2f);
        if (r < 6.6f) c = mix(c, {1, 1, 1}, r > 5.3f || r < 2.6f ? 0.85f : 0.22f);
    }
    return {c, 0.5f, 0.10f, 0.92f};
}

// --- a rev counter ---------------------------------------------------------------------------------------------------------------
constexpr float kFrom = 0.75f * kPi, kSweep = 1.5f * kPi; // (the scale: from the lower left, clockwise)
float needle(V3 p) {
    const float a = kFrom + kSweep * 0.70f;
    const float along = p.x * std::cos(a) + p.y * std::sin(a), across = -p.x * std::sin(a) + p.y * std::cos(a);
    return std::min(box({along - 6.5f, across, p.z - 2.1f}, {10, 1.0f - 0.035f * along, 0.6f}, 0.4f), disc({p.x, p.y, p.z - 2.2f}, 3.6f, 1.5f, 0.7f));
}
float gauge(V3 p) {
    const float ring = std::hypot(std::hypot(p.x, p.y) - 22.0f, p.z - 1.0f) - 2.4f;
    return std::min({disc(p, 22, 1.2f, 0.4f), ring, needle(p)});
}
Matter gauge_matter(V3 p) {
    const float r = std::hypot(p.x, p.y);
    if (needle(p) < 0.12f) return r < 3.8f ? Matter{{0.10f, 0.10f, 0.11f}, 0.8f, 0.25f} : Matter{{0.85f, 0.09f, 0.05f}, 0.4f, 0, 0.45f};
    if (r > 19.7f) return {{0.30f, 0.31f, 0.33f}, 1.0f, 0.62f};
    Matter face{{0.045f, 0.045f, 0.055f}, 0.25f, 0.06f};
    float at = std::atan2(p.y, p.x) - kFrom;
    if (at < -0.05f) at += 2 * kPi;
    const float share = at / kSweep;
    if (share < -0.01f || share > 1.01f) return face;
    const float step = share * 8, off = std::fabs(step - std::round(step)) / 8 * kSweep * r; // (units from the nearest mark)
    const bool red = share > 0.80f;
    if (r > 17.6f && r < 19.2f && red) return {{0.85f, 0.08f, 0.05f}, 0.2f, 0, 0.55f};
    if (r > 13.2f && r < 18.6f && off < 0.75f) return {red ? V3{0.9f, 0.15f, 0.1f} : V3{0.92f, 0.92f, 0.92f}, 0.2f, 0, 0.55f};
    return face;
}

// --- a steel gear wheel ------------------------------------------------------------------------------------------------------------
float gear(V3 p) {
    const float r = std::hypot(p.x, p.y), a = std::atan2(p.y, p.x), part = 2 * kPi / 10;
    const float t = a - std::round(a / part) * part, x = r * std::cos(t), y = r * std::sin(t);
    const float teeth = box({x - 19, y, p.z}, {5.5f, 3.6f - std::max(0.0f, x - 18) * 0.18f, 3.4f}, 0.9f);
    float body = std::min(disc(p, 19, 3.4f, 0.9f), teeth);
    body = std::max(body, 13.2f - r - std::min(0.0f, (std::fabs(p.z) - 1.4f)) * 40.0f * (r < 13.2f ? 1.0f : 0.0f)); // (a thinner web inside the rim)
    body = std::min(body, disc(p, 14, 1.4f, 0.3f));
    body = std::min(body, disc(p, 8.4f, 4.0f, 0.9f));
    return std::max(body, 4.6f - r);
}
Matter gear_matter(V3 p) {
    const float r = std::hypot(p.x, p.y);
    if (r > 8.4f && r < 13.2f && p.z < 2.0f) return {{0.13f, 0.135f, 0.15f}, 0.5f, 0.2f};
    return {{0.27f, 0.275f, 0.30f}, 0.9f, 0.62f};
}

constexpr Object kObjects[] = {
    {keyboard, keyboard_matter, 44, 14, -13, 40, 0.82f},
    {phone, phone_matter, 24, 24, -9, 38, 0.80f},
    {gauge, gauge_matter, 22, 24, 0, 27, 0.78f},
    {gear, gear_matter, 26, 30, 0, 28, 0.72f},
};

struct Look {
    float r = 0, g = 0, b = 0, a = 0;
};

// The object's own axes as the viewer sees them.
struct Pose {
    V3 x, y, z;
    explicit Pose(const Object& o) {
        const float l = o.lean * kPi / 180, t = o.turn * kPi / 180, r = o.roll * kPi / 180;
        const auto turned = [&](V3 v) {
            v = {v.x, v.y * std::cos(l) - v.z * std::sin(l), v.y * std::sin(l) + v.z * std::cos(l)};   // its top away
            v = {v.x * std::cos(t) + v.z * std::sin(t), v.y, -v.x * std::sin(t) + v.z * std::cos(t)}; // its right side away
            return V3{v.x * std::cos(r) - v.y * std::sin(r), v.x * std::sin(r) + v.y * std::cos(r), v.z};
        };
        x = turned({1, 0, 0}), y = turned({0, 1, 0}), z = turned({0, 0, 1});
    }
    V3 in(V3 v) const { return {dot(v, x), dot(v, y), dot(v, z)}; }
    V3 out(V3 v) const { return x * v.x + y * v.y + z * v.z; }
};

Look look(const Object& o, const Pose& pose, float sx, float sy) {
    constexpr float kEye = 170;
    const V3 eye = pose.in({0, 0, kEye}), way = pose.in(unit({sx, sy, -kEye}));
    float t = kEye - o.reach;
    for (int i = 0; i < 70 && t < kEye + o.reach; ++i) {
        const V3 p = eye + way * t;
        const float d = o.distance(p);
        if (d > 0.03f) {
            t += d * 0.85f;
            continue;
        }
        constexpr float e = 0.12f;
        const V3 n = pose.out(unit({o.distance({p.x + e, p.y, p.z}) - o.distance({p.x - e, p.y, p.z}), o.distance({p.x, p.y + e, p.z}) - o.distance({p.x, p.y - e, p.z}),
                                    o.distance({p.x, p.y, p.z + e}) - o.distance({p.x, p.y, p.z - e})}));
        const V3 light = unit({-0.45f, -0.75f, 0.65f}), view = pose.out(way) * -1.0f;
        const Matter m = o.matter(p);
        const V3 half = unit(light + view), back = n * (2 * dot(n, view)) - view;
        const float lit = 0.42f + 0.95f * std::max(0.0f, dot(n, light));
        const float gleam = m.shine * std::pow(std::max(0.0f, dot(n, half)), 38.0f) * 0.8f;
        const float edge = std::pow(1 - std::clamp(dot(n, view), 0.0f, 1.0f), 3.0f);
        // (the room: a bright ceiling over a dark floor)
        const float room = (0.12f + 0.88f * ramp(-0.25f, 1.15f, -back.y - (sx + sy) * 0.022f)) * (m.mirror * (1 - 0.3f * edge) + 0.35f * edge);
        const V3 c = m.color * (lit * (1 - m.glow) + m.glow) + V3{1, 1, 1.02f} * (gleam + room);
        return {std::min(c.x, 1.0f), std::min(c.y, 1.0f), std::min(c.z, 1.0f), 1};
    }
    return {};
}

} // namespace

gt3r::Tex1::Image picture(std::string_view path) {
    constexpr int kScale = 3, kPart = 2, kWide = 99 * kScale, kHigh = 45 * kScale; // (pixels a unit; places looked at in a pixel, each way)
    const Object& object = kObjects[path == kTouch ? 1 : path == kHud ? 2 : path == kMenu ? 3 : 0];
    const Pose pose(object);
    std::vector<Look> seen(size_t(kWide) * kHigh);
    for (int py = 0; py < kHigh; ++py)
        for (int px = 0; px < kWide; ++px) {
            Look& to = seen[size_t(py) * kWide + px];
            for (int k = 0; k < kPart * kPart; ++k) {
                const float x = ((float(px) + (float(k % kPart) + 0.5f) / kPart) / kScale - 49.5f) / object.size,
                            y = ((float(py) + (float(k / kPart) + 0.5f) / kPart) / kScale - 22) / object.size;
                if (x * x + y * y > object.reach * object.reach * 1.5f) continue;
                const Look l = look(object, pose, x, y);
                to.r += l.r, to.g += l.g, to.b += l.b, to.a += l.a;
            }
            to.r /= kPart * kPart, to.g /= kPart * kPart, to.b /= kPart * kPart, to.a /= kPart * kPart;
        }
    // The shadow on the tile: the object's outline, to the lower right, soft.
    const auto shadow = [&](int px, int py) {
        constexpr int kSoft = 3;
        float sum = 0;
        for (int j = -kSoft; j <= kSoft; ++j)
            for (int i = -kSoft; i <= kSoft; ++i) {
                const int x = px + i - 5, y = py + j - 5;
                if (x >= 0 && y >= 0 && x < kWide && y < kHigh) sum += seen[size_t(y) * kWide + x].a;
            }
        return sum / ((2 * kSoft + 1) * (2 * kSoft + 1)) * 0.6f;
    };
    gt3r::Tex1::Image out;
    out.width = kWide, out.height = kHigh, out.original_width = 99, out.original_height = 45;
    out.rgba.reserve(seen.size());
    for (int py = 0; py < kHigh; ++py)
        for (int px = 0; px < kWide; ++px) {
            const Look& l = seen[size_t(py) * kWide + px];
            const float all = l.a + (l.a < 1 ? shadow(px, py) * (1 - l.a) : 0.0f);
            const auto part = [&](float v) { return all > 0 ? u32(std::clamp(v / all, 0.0f, 1.0f) * 255 + 0.5f) : 0u; };
            out.rgba.push_back(part(l.r) | part(l.g) << 8 | part(l.b) << 16 | u32(all * 255 + 0.5f) << 24);
        }
    return out;
}

} // namespace gt4r::tile_pictures
