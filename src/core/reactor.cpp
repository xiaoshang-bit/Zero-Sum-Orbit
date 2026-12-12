#include "reactor.hpp"
#include "thermal.hpp"
#include <array>
#include <stdexcept>
namespace moonflight {
namespace {
// Chosen approximation: short-lived groups dominate immediately after a long
// run; after one hour the saturated residual is below 1% of prior thermal input.
// DOE-HDBK-1019/2-93 pp.32-34 describes the history dependence and approximate
// 5-6%/one-hour bounds, not these invented group constants.
constexpr std::array<double,6> lifetime={1.,10.,100.,1000.,10000.,100000.};
constexpr std::array<double,6> fraction={.018,.014,.010,.007,.004,.002};
constexpr double delayed_fraction=.055;
const std::vector<std::string> extensive_fields={"reactorFissionEnergyJ","reactorElectricalEnergyJ","reactorDepositedHeatJ"};
const std::vector<std::string> runtime_fields={"reactorDecayEnergyJ","reactorFissionEnergyJ","reactorElectricalEnergyJ","reactorDepositedHeatJ","reactorOperatingSeconds","reactorDecayHeatW","reactorFissionThermalW","reactorThermalReleasedW","reactorScrammed","reactorCoolantLost","reactorCoreExposed","reactorShutdownReason","reactorStatus","reactorThermalTransferred"};
Json inventory(const Json& part){return part.value("reactorDecayEnergyJ",Json::array({0.,0.,0.,0.,0.,0.}));}
const Json& inventory_view(const Json& part){static const Json cold=Json::array({0.,0.,0.,0.,0.,0.});auto found=part.find("reactorDecayEnergyJ");return found==part.end()?cold:*found;}
bool active(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true)&&!flag(p,"cppFragment")&&!flag(p,"reactorThermalTransferred");}
}
bool is_fission_reactor(const Json& d){return text(d,"generatorKind")=="fission";}
double reactor_inventory_energy(const Json& part){double energy=0;for(const auto& e:inventory_view(part))if(e.is_number())energy+=e.get<double>();return energy;}
double reactor_decay_heat(const Json& part){const auto& values=inventory_view(part);double power=0;for(size_t i=0;i<std::min(values.size(),lifetime.size());++i)if(values[i].is_number())power+=values[i].get<double>()/lifetime[i];return power;}
double reactor_electrical_power(const Json& p,const Json& d){
    if(!is_fission_reactor(d)||!active(p)||!flag(p,"enabled",true)||flag(p,"electronicsFailed")||flag(p,"reactorScrammed")||flag(p,"reactorCoolantLost")||flag(p,"breached"))return 0;
    const double health=std::clamp(number(p,"health",number(d,"hp"))/std::max(1.,number(d,"hp")),0.,1.);
    if(health<=.25)return 0;const double temperature=number(p,"temperatureK",285),derating=std::clamp((900-temperature)/250,0.,1.);
    return number(d,"ratedGenerationW")*std::clamp(number(p,"generatorLevel",1),0.,1.)*health*derating;
}
void reactor_shutdown(Json& p,const Json& d,const std::string& reason,bool coolant_lost){
    if(!is_fission_reactor(d))return;
    if(!flag(p,"reactorScrammed")||!p.contains("reactorShutdownReason")||reason=="destroyed"||reason=="penetrated"||reason=="fragmented")p["reactorShutdownReason"]=reason;
    p["reactorScrammed"]=true;p["electronicsFailed"]=true;
    if(coolant_lost){p["reactorCoolantLost"]=true;p["reactorCoreExposed"]=true;}
    const double decay=reactor_decay_heat(p);p["lastGeneratorPowerW"]=0.;p["reactorFissionThermalW"]=0.;p["reactorDecayHeatW"]=decay;p["reactorThermalReleasedW"]=decay;p["lastGeneratorWasteW"]=decay;
    p["reactorStatus"]=flag(p,"destroyed")?"destroyed":coolant_lost?"breached":"scrammed";
}
void reconcile_reactor_state(Json& p,const Json& d){
    if(!is_fission_reactor(d))return;validate_reactor_state(p);
    if(flag(p,"destroyed")||number(p,"health",number(d,"hp"))<=0)reactor_shutdown(p,d,"destroyed",true);
    else if(flag(p,"reactorCoolantLost")||flag(p,"breached"))reactor_shutdown(p,d,"cooling-loss",true);
    else if(number(p,"health",number(d,"hp"))<=number(d,"hp")*.25)reactor_shutdown(p,d,"shell-failure",true);
    else if(number(p,"temperatureK",285)>=900)reactor_shutdown(p,d,"overheat");
    else if(flag(p,"electronicsFailed")&&!flag(p,"reactorScrammed"))reactor_shutdown(p,d,"control-failure");
    p["reactorDecayHeatW"]=reactor_decay_heat(p);
    if(flag(p,"reactorScrammed"))p["reactorStatus"]=flag(p,"destroyed")?"destroyed":flag(p,"reactorCoolantLost")?"breached":"scrammed";
    else p["reactorStatus"]=reactor_electrical_power(p,d)>0?"running":reactor_inventory_energy(p)>1e-8?"shutdown":"cold";
}
ReactorStep advance_reactor(Json& p,const Json& d,double dt){
    ReactorStep result;if(!is_fission_reactor(d)||!(dt>0)||!std::isfinite(dt)||flag(p,"reactorThermalTransferred"))return result;
    reconcile_reactor_state(p,d);auto values=inventory(p);const double electric=reactor_electrical_power(p,d),efficiency=std::clamp(number(d,"conversionEfficiency",.3),.01,.9),input=electric/efficiency;
    const double before=reactor_inventory_energy(p);double decay_j=0;
    for(size_t i=0;i<lifetime.size();++i){const double initial=values[i].get<double>(),change=-std::expm1(-dt/lifetime[i]);
        const double target=fraction[i]*input*lifetime[i];values[i]=initial+(target-initial)*change;
        // Exact integral of the group's release during this constant-input step.
        decay_j+=initial*change+fraction[i]*input*(dt-lifetime[i]*change);
    }
    p["reactorDecayEnergyJ"]=values;result.fission_j=input*dt;result.electric_j=electric*dt;result.inventory_change_j=reactor_inventory_energy(p)-before;
    result.heat_j=std::max(0.,(1-delayed_fraction)*input*dt+decay_j-result.electric_j);
    for(const auto& item:std::vector<std::pair<std::string,double>>{{"reactorFissionEnergyJ",result.fission_j},{"reactorElectricalEnergyJ",result.electric_j},{"reactorDepositedHeatJ",result.heat_j}})p[item.first]=number(p,item.first)+item.second;
    p["reactorOperatingSeconds"]=number(p,"reactorOperatingSeconds")+(number(d,"ratedGenerationW")>0?electric/number(d,"ratedGenerationW")*dt:0);
    p["reactorFissionThermalW"]=input;p["reactorThermalReleasedW"]=(result.heat_j+result.electric_j)/dt;p["reactorDecayHeatW"]=reactor_decay_heat(p);
    p["lastGeneratorPowerW"]=electric;p["lastGeneratorWasteW"]=result.heat_j/dt;return result;
}
void advance_reactor_remnant(Json& p,const Json& d,double dt){
    if(!is_fission_reactor(d)||flag(p,"reactorThermalTransferred")||!(dt>0)||!std::isfinite(dt))return;
    reactor_shutdown(p,d,flag(p,"cppFragment")?"fragmented":"destroyed",true);const auto step=advance_reactor(p,d,dt);
    const bool fragment=flag(p,"cppFragment");double mass=fragment?number(p,"fragmentMassKg"):number(d,"dryMassKg");
    double area=fragment?4*PI*std::pow(number(p,"fragmentRadiusM"),2):number(d,"radiatingAreaM2",2*number(d,"width")*number(d,"height"));
    p["temperatureK"]=passive_thermal_step(number(p,"temperatureK",285),std::max(1.,mass*number(d,"heatCapacityJKgK",700)),step.heat_j/dt,area,number(d,"emissivity",.15),dt);
    p["lastWasteHeatW"]=step.heat_j/dt;
}
void reactor_fragment_state(const Json& source,Json& fragment,double weight){
    weight=std::clamp(weight,0.,1.);auto values=inventory(source);for(auto& value:values)value=value.get<double>()*weight;fragment["reactorDecayEnergyJ"]=values;
    for(const auto& field:extensive_fields)fragment[field]=number(source,field)*weight;
    fragment["reactorOperatingSeconds"]=number(source,"reactorOperatingSeconds");fragment["reactorScrammed"]=true;fragment["reactorCoolantLost"]=true;fragment["reactorCoreExposed"]=true;fragment["electronicsFailed"]=true;fragment["reactorShutdownReason"]="fragmented";fragment["reactorStatus"]="destroyed";fragment["reactorDecayHeatW"]=reactor_decay_heat(fragment);fragment["lastGeneratorPowerW"]=0.;
}
void clear_reactor_inventory(Json& p,bool transferred){
    if(!p.is_object())return;p["reactorDecayEnergyJ"]=Json::array({0.,0.,0.,0.,0.,0.});p["reactorDecayHeatW"]=0.;p["reactorFissionThermalW"]=0.;p["reactorThermalReleasedW"]=0.;p["lastGeneratorPowerW"]=0.;p["lastGeneratorWasteW"]=0.;if(transferred){p["reactorThermalTransferred"]=true;for(const auto& field:extensive_fields)p[field]=0.;}
}
void validate_reactor_state(const Json& p){
    auto check=[&](const Json& v){if(!v.is_number()||!std::isfinite(v.get<double>())||v.get<double>()<0||v.get<double>()>1e24)throw std::invalid_argument("Invalid reactor energy state");};
    if(p.contains("reactorDecayEnergyJ")){const auto& values=p["reactorDecayEnergyJ"];if(!values.is_array()||values.size()!=lifetime.size())throw std::invalid_argument("Invalid reactor inventory groups");for(const auto& v:values)check(v);}
    for(const auto& field:extensive_fields)if(p.contains(field))check(p[field]);
    for(const auto* field:{"reactorOperatingSeconds","reactorDecayHeatW","reactorFissionThermalW","reactorThermalReleasedW"})if(p.contains(field))check(p[field]);
    for(const auto* field:{"reactorScrammed","reactorCoolantLost","reactorCoreExposed","reactorThermalTransferred"})if(p.contains(field)&&!p[field].is_boolean())throw std::invalid_argument("Invalid reactor state flag");
    if(p.contains("fragmentSource"))validate_reactor_state(p["fragmentSource"]);
}
void strip_reactor_runtime(Json& p){for(const auto& field:runtime_fields)p.erase(field);}
}
