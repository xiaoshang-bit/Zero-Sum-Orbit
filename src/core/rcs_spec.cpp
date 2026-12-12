#include "rcs_spec.hpp"
#include "catalog.hpp"
#include <stdexcept>
namespace moonflight {
bool propellant_tank_feeds(const Json& p){auto state=p.find("cppTankFluid");return state==p.end()||!flag(*state,"gaseous")||number(*state,"pressurePa")>1000.;}
double propellant_inventory_kg(const Json& parts,const std::string& component){double sum=0;for(const auto& p:parts)if(!flag(p,"destroyed")&&flag(p,"attached",true)&&propellant_tank_feeds(p)&&text(p,"fuelId")==component)sum+=number(p,"fuelKg");return sum;}
double available_propellant_kg(const Catalog& c,const Json& parts,const std::string& resource){double direct=propellant_inventory_kg(parts,resource);if(c.fuels.contains(resource)&&c.fuels[resource].contains("recipe")){double limiting=1e100;for(const auto& item:c.fuels[resource]["recipe"].items())limiting=std::min(limiting,propellant_inventory_kg(parts,item.key())/item.value().get<double>());if(limiting<1e90)direct+=limiting;}return direct<1e-8?0:direct;}

int rcs_direction_count(const Json& p){
    auto it=p.find("rcsDirectionCount");if(it==p.end())return 1;
    if(!it->is_number())throw std::invalid_argument("RCS direction count must be 1, 2 or 3");const double count=it->get<double>();
    if(!std::isfinite(count)||count<1||count>3||std::floor(count)!=count)throw std::invalid_argument("RCS direction count must be 1, 2 or 3");return int(count);
}
Json rcs_nozzle_angles(int count){if(count<1||count>3)throw std::invalid_argument("Invalid RCS direction count");Json result=Json::array({-PI/2});if(count>=2)result.push_back(PI);if(count>=3)result.push_back(0.);return result;}
void configure_rcs_definition(const Json& base,const Json& p,Json& d){
    const int count=rcs_direction_count(p);d["rcsDirectionCount"]=count;d["nozzleAngles"]=rcs_nozzle_angles(count);
    d["dryMassKg"]=number(base,"dryMassKg")*(1.+.65*(count-1));d["hp"]=number(base,"hp")*(1.+.5*(count-1));d["baseCostUSD"]=number(base,"baseCostUSD")*(1.+.65*(count-1));
    d["rcsSingleWidthM"]=number(base,"rcsSingleWidthM",number(base,"width"));d["rcsSingleHeightM"]=number(base,"rcsSingleHeightM",number(base,"height"));
    d["electricalExhaustPowerW"]=(text(base,"rcsVariant")=="hall-xenon"||flag(base,"electrothermal"))?.5*number(base,"forceN")*G0*number(base,"ispSeconds"):0.;
}
double rcs_nozzle_power_w(const Json& d,double level){return level>1e-8?std::max(0.,number(d,"nozzlePowerW")):0.;}
double rcs_nozzle_heat_w(const Json& d,double level){return std::clamp(level,0.,1.)*.5*number(d,"forceN")*G0*number(d,"ispSeconds")*number(d,"structuralHeatFraction");}
double rcs_nozzle_electrical_export_w(const Json& d,double level){return std::clamp(level,0.,1.)*number(d,"electricalExhaustPowerW");}
}
