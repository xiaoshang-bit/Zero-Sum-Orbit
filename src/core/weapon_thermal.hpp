#pragma once
#include "common.hpp"

namespace moonflight {
// temperatureK is the energy-equivalent mean of the existing part heat capacity.
// E describes redistribution within that capacity, not another store of energy:
// C_l(T_l-T_mean) = E = -C_b(T_b-T_mean).
inline bool weapon_thermal_active(const Json& d){return d.contains("gunId")||d.contains("laserId");}
inline bool weapon_thermal_laser(const Json& d){return d.contains("laserId");}
inline double weapon_thermal_capacity(const Json& p,const Json& d){return std::max(1.,number(d,"dryMassKg",1)*number(d,"heatCapacityJKgK",700)+number(p,"fuelKg")*1800);}
inline double weapon_local_fraction(const Json& d){return std::clamp(number(d,"thermalLocalCapacityFraction",weapon_thermal_laser(d)?.12:text(d,"gunId")=="railgun"?.08:d.contains("ciwsVariant")?.01:.06),.005,.35);}
inline double weapon_local_temperature(const Json& p,const Json& d,double capacity){return number(p,"temperatureK",285)+(weapon_thermal_active(d)?number(p,"weaponLocalExcessJ")/(std::max(1.,capacity)*weapon_local_fraction(d)):0);}
inline double weapon_body_temperature(const Json& p,const Json& d,double capacity){return number(p,"temperatureK",285)-(weapon_thermal_active(d)?number(p,"weaponLocalExcessJ")/(std::max(1.,capacity)*(1-weapon_local_fraction(d))):0);}
inline double weapon_local_temperature(const Json& p,const Json& d){return weapon_local_temperature(p,d,weapon_thermal_capacity(p,d));}
inline double weapon_body_temperature(const Json& p,const Json& d){return weapon_body_temperature(p,d,weapon_thermal_capacity(p,d));}
inline void update_weapon_thermal_telemetry(Json& p,const Json& d,double capacity){
    if(!weapon_thermal_active(d))return;
    p["weaponBodyTemperatureK"]=weapon_body_temperature(p,d,capacity);
    p[weapon_thermal_laser(d)?"opticTemperatureK":"barrelTemperatureK"]=weapon_local_temperature(p,d,capacity);
}
inline void apply_weapon_body_heat(Json& p,const Json& d,double capacity,double joules){
    capacity=std::max(1.,capacity);p["temperatureK"]=number(p,"temperatureK",285)+joules/capacity;
    if(weapon_thermal_active(d)){p["weaponLocalExcessJ"]=number(p,"weaponLocalExcessJ")-weapon_local_fraction(d)*joules;update_weapon_thermal_telemetry(p,d,capacity);}
}
inline void apply_weapon_local_heat(Json& p,const Json& d,double capacity,double joules){
    capacity=std::max(1.,capacity);p["temperatureK"]=number(p,"temperatureK",285)+joules/capacity;
    if(weapon_thermal_active(d)){p["weaponLocalExcessJ"]=number(p,"weaponLocalExcessJ")+(1-weapon_local_fraction(d))*joules;update_weapon_thermal_telemetry(p,d,capacity);}
}
inline double weapon_thermal_cutoff(const Json& d,const Json& weapon){return number(d,"thermalBarrelCutoffK",weapon_thermal_laser(d)?number(weapon,"thermalCutoffK",450):text(d,"gunId")=="railgun"?1100:1200);}
inline double weapon_thermal_body_cutoff(const Json& d){return number(d,"thermalBodyCutoffK",weapon_thermal_laser(d)?430:850);}
inline double weapon_thermal_damage(const Json& d){return number(d,"thermalBodyDamageK",weapon_thermal_laser(d)?500:900);}
inline double weapon_thermal_critical(const Json& d){return number(d,"thermalBodyCriticalK",weapon_thermal_laser(d)?800:1250);}
inline bool weapon_thermal_protected(const Json& p,const Json& d,const Json& weapon){return flag(p,"weaponThermalTrip")||weapon_local_temperature(p,d)>=weapon_thermal_cutoff(d,weapon)||weapon_body_temperature(p,d)>=weapon_thermal_body_cutoff(d);}
inline double weapon_thermal_output_fraction(const Json& p,const Json& d,const Json& weapon){
    const double cutoff=weapon_thermal_cutoff(d,weapon),band=weapon_thermal_laser(d)?55:180;
    return std::clamp((cutoff-weapon_local_temperature(p,d))/band,.15,1.);
}
inline void advance_weapon_thermal(Json& p,const Json& d,double capacity,double dt,bool never){
    if(!weapon_thermal_active(d))return;
    // This exponential is the exact isolated two-node conduction step. It moves
    // heat into the body without adding it again to the energy-equivalent mean.
    const double tau=std::max(.1,number(d,"thermalLocalEqualizationS",weapon_thermal_laser(d)?10:45));
    const double before=number(p,"weaponLocalExcessJ"),after=before*std::exp(-std::max(0.,dt)/tau);
    p["weaponLocalExcessJ"]=after;p["weaponLocalToBodyW"]=dt>0?(before-after)/dt:0;
    update_weapon_thermal_telemetry(p,d,capacity);
    // Trip thresholds are set by the firing path using the weapon specification.
    // Cooling must continue even while disabled, empty, unselected or not firing.
    if(never)p["weaponThermalTrip"]=false;
    else if(flag(p,"weaponThermalTrip")&&weapon_local_temperature(p,d,capacity)<number(p,"weaponThermalCutoffK",weapon_thermal_laser(d)?450:1200)-(weapon_thermal_laser(d)?30:120)&&weapon_body_temperature(p,d,capacity)<weapon_thermal_body_cutoff(d)-(weapon_thermal_laser(d)?20:80))p["weaponThermalTrip"]=false;
}
}
