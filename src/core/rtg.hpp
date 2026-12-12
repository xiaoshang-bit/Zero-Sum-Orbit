#pragma once
#include "common.hpp"
#include "thermal.hpp"
#include <stdexcept>
namespace moonflight {
// Radioisotope decay is independent of the converter switch or electronics.
// The fixed thermoelectric efficiency is a game approximation; long-term
// thermocouple degradation and internal hot/cold junctions are not resolved.
inline bool is_rtg(const Json& d){return text(d,"generatorKind")=="rtg";}
inline double rtg_half_life_s(const Json& d){return number(d,"radioisotopeHalfLifeYears",87.7)*365.25*86400.;}
inline double rtg_decay_fraction(const Json& d,double mission_time_s){
    const double half=rtg_half_life_s(d);
    return std::isfinite(mission_time_s)&&std::isfinite(half)&&half>0?std::exp2(-std::max(0.,mission_time_s)/half):0.;
}
inline double rtg_source_fraction(const Json& p){
    if(flag(p,"rtgThermalTransferred"))return 0.;
    return std::clamp(number(p,"rtgSourceFraction",flag(p,"cppFragment")?0.:1.),0.,1.);
}
inline double rtg_thermal_power(const Json& p,const Json& d,double time_s){
    return is_rtg(d)?std::max(0.,number(d,"sourceThermalW"))*rtg_decay_fraction(d,time_s)*rtg_source_fraction(p):0.;
}
inline double rtg_electrical_power(const Json& p,const Json& d,double time_s){
    if(!is_rtg(d)||!flag(p,"enabled",true)||flag(p,"electronicsFailed")||flag(p,"destroyed")||!flag(p,"attached",true)||flag(p,"cppFragment"))return 0.;
    const double health=std::clamp(number(p,"health",number(d,"hp"))/std::max(1e-12,number(d,"hp")),0.,1.);
    return std::min(rtg_thermal_power(p,d,time_s),std::max(0.,number(d,"ratedGenerationW"))*rtg_decay_fraction(d,time_s)*health*rtg_source_fraction(p));
}
inline double rtg_source_energy(const Json& p,const Json& d,double time_s,double dt){
    if(!(dt>0)||!std::isfinite(dt))return 0.;
    const double rate=std::log(2.)/rtg_half_life_s(d);
    return rate>0&&std::isfinite(rate)?rtg_thermal_power(p,d,time_s)*(-std::expm1(-rate*dt))/rate:0.;
}
inline void clear_rtg_inventory(Json& p){
    p["rtgSourceFraction"]=0.;p["rtgThermalTransferred"]=true;
    p.erase("reactorIntegratedThisStep");
    p["lastGeneratorPowerW"]=p["lastGeneratorWasteW"]=p["lastWasteHeatW"]=0.;
}
inline void rtg_fragment_state(const Json& source,Json& fragment,double mass_fraction){
    // A bounded homogeneous-source approximation, like the existing fission
    // remnant model. Fractions sum to the original source, never to one per
    // shard. The complete hidden remnant is cleared after successful fracture.
    fragment["rtgSourceFraction"]=rtg_source_fraction(source)*std::clamp(mass_fraction,0.,1.);
    fragment["rtgThermalTransferred"]=false;fragment["enabled"]=false;
    fragment["electronicsFailed"]=true;fragment["lastGeneratorPowerW"]=0.;
    if(flag(source,"reactorIntegratedThisStep"))fragment["reactorIntegratedThisStep"]=true;
}
inline void advance_rtg_remnant(Json& p,const Json& d,double time_s,double dt){
    if(!is_rtg(d)||rtg_source_fraction(p)<=0||!(dt>0)||!std::isfinite(dt))return;
    const bool fragment=flag(p,"cppFragment");
    const double mass=fragment?number(p,"fragmentMassKg"):number(d,"dryMassKg");
    const double area=fragment?4*PI*std::pow(number(p,"fragmentRadiusM"),2):number(d,"radiatingAreaM2");
    const double heat=rtg_source_energy(p,d,time_s,dt)/dt;
    p["temperatureK"]=passive_thermal_step(number(p,"temperatureK",285),std::max(1.,mass*number(d,"heatCapacityJKgK",700)),heat,area,number(d,"emissivity",.85),dt);
    p["enabled"]=false;p["electronicsFailed"]=true;
    p["lastGeneratorPowerW"]=0.;p["lastGeneratorWasteW"]=p["lastWasteHeatW"]=heat;
}
inline void validate_rtg_state(const Json& p){
    if(p.contains("rtgSourceFraction")&&(!p["rtgSourceFraction"].is_number()||!std::isfinite(number(p,"rtgSourceFraction"))||number(p,"rtgSourceFraction")<0||number(p,"rtgSourceFraction")>1))throw std::invalid_argument("Invalid RTG source fraction");
    if(p.contains("rtgThermalTransferred")&&!p["rtgThermalTransferred"].is_boolean())throw std::invalid_argument("Invalid RTG inventory transfer flag");
    if(p.contains("fragmentSource"))validate_rtg_state(p["fragmentSource"]);
}
inline void strip_rtg_runtime(Json& p){p.erase("rtgSourceFraction");p.erase("rtgThermalTransferred");}
}
