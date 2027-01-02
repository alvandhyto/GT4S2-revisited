#pragma once

// The RetroAchievements page's rows on the game's own menus (screen_achievements.cpp): an achievement a row, its state and points
// at the right, what it asks for under its name and, whole, in the line of help.

#include "achievements/client.h"
#include "gt4r/app/page.h"

#include <algorithm>
#include <string>
#include <vector>

namespace gt4r::achievement_rows {

enum Tab { kAll, kLocked, kUnlocked, kAccount, kTabs };

inline int count(const std::vector<gt3r::ra::Achievement>& list, int tab) {
    if (tab == kAll) return int(list.size());
    return int(std::count_if(list.begin(), list.end(), [&](const auto& a) { return a.unlocked == (tab == kUnlocked); }));
}

inline std::vector<std::string> tabs(const std::vector<gt3r::ra::Achievement>& list) {
    return {"All (" + std::to_string(count(list, kAll)) + ")", "Locked (" + std::to_string(count(list, kLocked)) + ")",
            "Unlocked (" + std::to_string(count(list, kUnlocked)) + ")", "Account"};
}

// "12 of 120 unlocked   85 points"
inline std::string summary(const std::vector<gt3r::ra::Achievement>& list) {
    gt3r::u32 points = 0;
    for (const auto& a : list) points += a.unlocked ? a.points : 0;
    return std::to_string(count(list, kUnlocked)) + " of " + std::to_string(list.size()) + " unlocked   " + std::to_string(points) + (points == 1 ? " point" : " points");
}

// `syncing`: the server has not all the unlocks yet.
inline std::string state(const gt3r::ra::Achievement& a, bool syncing) {
    if (a.pending && syncing) return "Pending sync";
    if (a.unlocked || a.pending) return "Unlocked";
    if (a.unsupported) return "Unavailable";
    if (a.challenge) return "Challenge active";
    return a.progress.empty() ? "Locked" : a.progress;
}

inline void add(PageRows& rows, const std::vector<gt3r::ra::Achievement>& list, int tab, bool syncing) {
    for (const auto& a : list) {
        if (tab != kAll && a.unlocked != (tab == kUnlocked)) continue;
        PageRow& r = rows.info(a.title, state(a, syncing) + "   " + std::to_string(a.points) + (a.points == 1 ? " pt" : " pts"));
        r.tag = a.description, r.help = a.description.empty() ? a.title : a.description;
    }
}

} // namespace gt4r::achievement_rows
