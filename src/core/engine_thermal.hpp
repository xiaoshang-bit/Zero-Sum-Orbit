#pragma once
#include "weapon_thermal.hpp"
namespace moonflight {
// The nozzle and housing partition the EXISTING part heat capacity. The mean
// temperature owns all energy; excess redistributes it, adding no second store.
inline bool engine_thermal_active(const Json& d){const auto category=text(d,"category");return category=="engine"||category=="rcs";}
inline double engine_nozzle_fraction(const Json& d){return std::clamp(number(d,"nozzleCapacityFraction",text(d,"category")=="rcs"?.06:d.contains("ntrVariant")?.025:.035),.005,.25);}
inline double engine_nozzle_temperature(const Json& p,const Json& d,double capacity){return number(p,"temperatureK",285)+number(p,"engineNozzleExcessJ")/(std::max(1.,capacity)*engine_nozzle_fraction(d));}
inline double engine_body_temperature(const Json& p,const Json& d,double capacity){return number(p,"temperatureK",285)-number(p,"engineNozzleExcessJ")/(std::max(1.,capacity)*(1-engine_nozzle_fraction(d)));}
inline double engine_nozzle_temperature(const Json& p,const Json& d){return engine_nozzle_temperature(p,d,weapon_thermal_capacity(p,d));}
inline double engine_body_temperature(const Json& p,const Json& d){return engine_body_temperature(p,d,weapon_thermal_capacity(p,d));}
inline void update_engine_thermal_telemetry(Json& p,const Json& d,double capacity){p["nozzleTemperatureK"]=engine_nozzle_temperature(p,d,capacity);p["engineBodyTemperatureK"]=engine_body_temperature(p,d,capacity);}
inline void apply_engine_body_heat(Json& p,const Json& d,double capacity,double joules){capacity=std::max(1.,capacity);p["temperatureK"]=number(p,"temperatureK",285)+joules/capacity;p["engineNozzleExcessJ"]=number(p,"engineNozzleExcessJ")-engine_nozzle_fraction(d)*joules;update_engine_thermal_telemetry(p,d,capacity);}
inline void apply_engine_nozzle_heat(Json& p,const Json& d,double capacity,double joules){capacity=std::max(1.,capacity);p["temperatureK"]=number(p,"temperatureK",285)+joules/capacity;p["engineNozzleExcessJ"]=number(p,"engineNozzleExcessJ")+(1-engine_nozzle_fraction(d))*joules;update_engine_thermal_telemetry(p,d,capacity);}
inline double engine_body_cutoff(const Json& d){return number(d,"engineBodyCutoffK",number(d,"damageTemperatureK",d.contains("ntrVariant")?1100:text(d,"category")=="rcs"?900:950)-75);}
inline double engine_nozzle_cutoff(const Json& d){return number(d,"nozzleCutoffK",text(d,"category")=="rcs"?1200:d.contains("ntrVariant")?1750:1500);}
inline double engine_nozzle_damage(const Json& d){return number(d,"nozzleDamageK",engine_nozzle_cutoff(d)+100);}
inline double engine_nozzle_critical(const Json& d){return number(d,"nozzleCriticalK",engine_nozzle_damage(d)+500);}
inline bool engine_thermal_protected(const Json& p,const Json& d){return flag(p,"engineThermalFailed")||flag(p,"engineThermalTrip")||engine_body_temperature(p,d)>=engine_body_cutoff(d)||engine_nozzle_temperature(p,d)>=engine_nozzle_cutoff(d);}
inline void advance_engine_thermal(Json& p,const Json& d,double capacity,double dt,bool never){
 if(!engine_thermal_active(d))return;if(never){p["temperatureK"]=285.;p["engineNozzleExcessJ"]=0.;p["engineThermalTrip"]=false;p["engineNozzleToBodyW"]=0.;update_engine_thermal_telemetry(p,d,capacity);return;}
 const double tau=std::max(.1,number(d,"nozzleEqualizationS",text(d,"category")=="rcs"?35:d.contains("ntrVariant")?180:90)),before=number(p,"engineNozzleExcessJ"),after=before*std::exp(-std::max(0.,dt)/tau);p["engineNozzleExcessJ"]=after;p["engineNozzleToBodyW"]=dt>0?(before-after)/dt:0.;update_engine_thermal_telemetry(p,d,capacity);
}
inline void update_engine_thermal_protection(Json& p,const Json& d,double capacity,bool never){
 if(!engine_thermal_active(d))return;update_engine_thermal_telemetry(p,d,capacity);if(never){p["engineThermalTrip"]=false;return;}
 const double body=engine_body_temperature(p,d,capacity),nozzle=engine_nozzle_temperature(p,d,capacity),body_limit=engine_body_cutoff(d),nozzle_limit=engine_nozzle_cutoff(d);
 if(body>=body_limit||nozzle>=nozzle_limit)p["engineThermalTrip"]=true;
 else if(flag(p,"engineThermalTrip")&&body<body_limit-100&&nozzle<nozzle_limit-150)p["engineThermalTrip"]=false;
 if(body>=number(d,"criticalTemperatureK",d.contains("ntrVariant")?1800:1500)||nozzle>=engine_nozzle_critical(d))p["engineThermalFailed"]=true;
}
inline double thermal_body_temperature(const Json& p,const Json& d,double capacity){return engine_thermal_active(d)?engine_body_temperature(p,d,capacity):weapon_body_temperature(p,d,capacity);}
inline double thermal_local_fraction(const Json& d){return engine_thermal_active(d)?engine_nozzle_fraction(d):weapon_thermal_active(d)?weapon_local_fraction(d):0.;}
inline void apply_thermal_body_heat(Json& p,const Json& d,double capacity,double joules){if(engine_thermal_active(d))apply_engine_body_heat(p,d,capacity,joules);else apply_weapon_body_heat(p,d,capacity,joules);}
inline double engine_nozzle_area_fraction(const Json& d){return std::clamp(number(d,"nozzleRadiatingAreaFraction",.18),0.,.5);}
inline bool engine_has_integrated_cooling(const Json& d){return d.contains("ntrVariant")||d.contains("fusionVariant");}
inline double engine_radiated_power_w(const Json& p,const Json& d){
 const double width=number(d,"width"),height=number(d,"height"),area=number(d,"radiatingAreaM2",2*(width*height+width*.5+height*.5)),nozzle_area=area*engine_nozzle_area_fraction(d),body_area=area-nozzle_area,extra=engine_has_integrated_cooling(d)?number(d,"builtInCoolingAreaM2"):0.;
 const auto fourth=[](double temperature){return std::max(0.,std::pow(std::max(3.,temperature),4)-81.);};
 return 5.670374419e-8*((body_area*number(d,"emissivity",.025)+extra*number(d,"builtInCoolingEmissivity",.88))*fourth(engine_body_temperature(p,d))+nozzle_area*number(d,"nozzleEmissivity",.65)*fourth(engine_nozzle_temperature(p,d)));
}
}
