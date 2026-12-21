#pragma once
#include "common.hpp"

namespace moonflight {
// Flight-only thermal state. Pristine design views clear these fields; a
// continuing flight/refit or save restore preserves the physical local store.
inline constexpr const char* THERMAL_RUNTIME_FIELDS[]={
    "engineNozzleExcessJ","nozzleTemperatureK","engineBodyTemperatureK",
    "engineNozzleToBodyW","lastNozzleAbsorbedHeatW","lastNozzleRadiatedHeatW",
    "engineThermalTrip","engineThermalFailed","engineOverheatDamage",
    "weaponLocalExcessJ","weaponBodyTemperatureK","barrelTemperatureK",
    "opticTemperatureK","weaponLocalToBodyW","weaponThermalTrip",
    "weaponThermalCutoffK","weaponThermalOutputFraction",
    "weaponHeatGeneratedJ","gunConversionHeatJ","cppWeaponHeatAccountedJ",
    "lastWeaponWasteHeatW","lastCircuitHeatW","lastRadiatedHeatW",
    "lastThermalSourceHeatW","thermalLoopTemperatureK",
    "laserSurfaceSite","laserSurfaceExposureS","laserSurfaceEnergyJ",
    "laserSurfaceCapacityJK","laserSurfaceTemperatureK",
    "cppThermalAccountedTemperatureK"
};
inline void strip_thermal_runtime(Json& part){for(const auto* key:THERMAL_RUNTIME_FIELDS)part.erase(key);}
inline void preserve_thermal_runtime(Json& next,const Json& previous){for(const auto* key:THERMAL_RUNTIME_FIELDS)if(previous.contains(key))next[key]=previous[key];}
}
