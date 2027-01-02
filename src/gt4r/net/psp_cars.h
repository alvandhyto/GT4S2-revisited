#pragma once

// Spec II's patches that add or change cars, online: every Spec II disc races every other (net/identity.h), and a car that is not
// the same on all the players' discs does not race. The "PSP cars" patch adds 33 and changes two; "LM Restoration" (V2.4) adds
// none and gives 13 other specifications, among them the PSP patch's two, which it makes the same as that patch does.

#include "gt4r/base/types.h"

#include <string>
#include <string_view>
#include <vector>

namespace gt4r::net {

// Which Spec II disc a player has, in its record (lobby.h).
enum class SpecIIDisc : u8 { None = 0, Plain = 1, PspCars = 2, LmRestoration = 3, PspLm = 4 }; // (PspLm: both patches' cars)

// The patch's cars: its 33 own, and the two it changes (hsr2_concept_89, slr_mclaren_03).
bool psp_patch_car(std::string_view label);
// The 13 cars LM Restoration changes.
bool lm_patch_car(std::string_view label);
// The 11 of them the PSP patch does not change: in a lobby they race by the host's specifications (net/car_specs.h).
bool lm_only_car(std::string_view label);
// Whether both discs have LM Restoration, or neither: those 11 are alike on them.
bool same_lm_cars(SpecIIDisc a, SpecIIDisc b);
// Which make of the car a disc has: equal numbers build it alike (0: Spec II v1.10's, or none for a car only a patch has).
int car_version(std::string_view label, SpecIIDisc disc);

// What a mod car is made of, for the same rule (mod_car_package.h, car_bases).
struct CarBases {
    bool foreign = false;          // made from the records of a car this Spec II disc does not have
    std::vector<std::string> cars; // the disc's cars its data, body and parts are taken from
};

} // namespace gt4r::net
