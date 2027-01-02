#include "gt4r/formats/db/mod_car_camera_edit.h"

#include "base/config.h"

#include <cstdio>
#include <vector>

namespace gt4r::db {

namespace {
std::string plain(float v, int decimals) {
    char t[48];
    std::snprintf(t, sizeof t, "%.*f", decimals, double(v));
    std::string s = t;
    if (s.find('.') != std::string::npos) {
        s.erase(s.find_last_not_of('0') + 1);
        if (s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}
} // namespace

std::string mod_car_camera_value(size_t i, const ModCarCamera& c) {
    const ModCarCameraPlace& p = kModCarCameras[i];
    std::string s = plain(c.pos[0], 3) + " " + plain(c.pos[1], 3) + " " + plain(c.pos[2], 3);
    if (p.place == 0 || p.place == 1) return s;
    s += " " + plain(c.pitch.value_or(p.pitch), 1) + " " + plain(c.fov.value_or(p.fov), 1) + " " + plain(c.yaw.value_or(p.yaw), 1);
    return s;
}

std::string with_mod_car_camera(std::string_view text, size_t i, const ModCarCamera& c) {
    const std::string key = std::string("camera_") + kModCarCameras[i].name, value = mod_car_camera_value(i, c);
    const std::string_view end = text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    struct Span {
        size_t from, to; // the line without its end
    };
    std::optional<Span> line, last; // the key's line; [model]'s last line that is not empty
    bool model = false;
    for (size_t at = 0; at < text.size();) {
        size_t stop = text.find('\n', at);
        const size_t next = stop == std::string_view::npos ? text.size() : stop + 1;
        if (stop == std::string_view::npos) stop = text.size();
        if (stop > at && text[stop - 1] == '\r') --stop;
        std::string_view raw = text.substr(at, stop - at);
        if (at == 0 && raw.substr(0, 3) == "\xEF\xBB\xBF") raw.remove_prefix(3);
        const std::string_view s = gt3r::trim(raw);
        if (!s.empty() && s[0] == '[') {
            const size_t close = s.find(']');
            model = close != std::string_view::npos && gt3r::to_lower(gt3r::trim(s.substr(1, close - 1))) == "model";
        } else if (const size_t eq = s.find('='); model && !s.empty() && s[0] != ';' && s[0] != '#' && eq != std::string_view::npos && gt3r::to_lower(gt3r::trim(s.substr(0, eq))) == key)
            line = Span{at, stop};
        if (model && !s.empty()) last = Span{at, stop};
        at = next;
    }
    std::string out(text);
    if (line) {
        const std::string_view old = text.substr(line->from, line->to - line->from);
        const size_t eq = old.find('=');
        // (the line's own comment stays: a ; or # after a space)
        size_t note = std::string_view::npos;
        for (size_t k = eq + 1; k < old.size() && note == std::string_view::npos; ++k)
            if ((old[k] == ';' || old[k] == '#') && (old[k - 1] == ' ' || old[k - 1] == '\t')) note = k;
        std::string now = std::string(old.substr(0, eq + 1)) + " " + value;
        if (note != std::string_view::npos) now += "  " + std::string(old.substr(note));
        out.replace(line->from, line->to - line->from, now);
    } else if (last) {
        out.insert(last->to, std::string(end) + key + " = " + value);
    } else {
        if (!out.empty() && out.back() != '\n') out += end;
        out += std::string(end) + "[model]" + std::string(end) + key + " = " + value + std::string(end);
    }
    return out;
}

} // namespace gt4r::db
