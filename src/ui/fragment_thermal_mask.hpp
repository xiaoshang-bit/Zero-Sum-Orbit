#pragma once
#include "core/damage_effects.hpp"
#include "core/panels.hpp"
#include "core/weapon_thermal.hpp"
#include <cmath>

namespace moonflight::visual {
// Only mask existence belongs in the immutable mesh key. Spectrum/intensity
// remain live draw properties, so ordinary cooling never rebuilds geometry.
struct FragmentThermalMask {
    ThermalEmission body,local;
    unsigned channels=0;
    bool body_needed() const {return (channels&1)!=0;}
    bool local_needed() const {return (channels&2)!=0;}
};
inline FragmentThermalMask fragment_thermal_mask(const Json& part,const Json& definition,
                                                bool panel,bool ciws,bool emission_context,bool rear){
    const double emissivity=number(definition,"emissivity",.8);
    FragmentThermalMask result{thermal_emission(weapon_body_temperature(part,definition),emissivity),
                               thermal_emission(weapon_local_temperature(part,definition),emissivity)};
    if(!emission_context||rear)return result;
    bool body=result.body.visible;
    if(panel){
        body=false;
        // Match thermal_panel_emission_mesh exactly, including its cache's
        // temperature rounding and the hotter root of a cold-mean panel.
        for(double temperature:panel_temperature_nodes(part))
            body=body||panel_thermal_emission(std::round(temperature*4)/4,emissivity).visible;
    }
    if(body)result.channels|=1;
    if(definition.contains("gunId")&&result.local.visible&&(!ciws||result.local.intensity>result.body.intensity))
        result.channels|=2;
    return result;
}
}
