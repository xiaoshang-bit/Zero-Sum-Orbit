#pragma once
#include "core/common.hpp"
namespace moonflight {
inline double effects_volume(const Json& preferences) {
    // Keep existing saved effects settings when they become the common mixer.
    return flag(preferences,"armorSounds",true)
        ? std::clamp(number(preferences,"armorSoundVolume",.75),0.,1.) : 0.;
}
}
