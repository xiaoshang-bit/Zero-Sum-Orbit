#include "presentation.hpp"
#include "ntr_geometry.hpp"
#include "fusion_geometry.hpp"
#include "chemical_engine_geometry.hpp"
#include "rcs_geometry.hpp"
#include "panels.hpp"
#include "ciws_munition.hpp"
namespace moonflight {
namespace {bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}}
Json demand_budget(const Catalog& c,const Json& parts,bool actual,double generation){
    const bool requested_actual=actual;bool telemetry_ready=false;
    for(const auto& p:parts)if(live(p)&&(p.contains("lastElectricalW")||p.contains("lastWasteHeatW"))){telemetry_ready=true;break;}
    // A fresh, paused flight has not integrated any resource sample. Display
    // an explicitly labelled design envelope, without inventing a measurement
    // or advancing time. A recorded zero remains a real zero after sampling.
    if(actual&&!telemetry_ready)actual=false;
    Json rows=Json::array(),capacity={{"power",0.},{"low",0.},{"high",0.},{"crew",0.}},totals=capacity,cooling={{"low",0.},{"high",0.}};
    Json solar={{"low",0.},{"high",0.},{"external",0.}},solar_bound=solar;
    double available=0,seats=0,manifest=0,dry=0,workload=0;bool probe=false;
    for(const auto& p:parts)if(live(p)){const auto& d=c.definition(p);auto cat=text(d,"category");bool enabled=flag(p,"enabled",true)&&!flag(p,"electronicsFailed");dry+=number(d,"dryMassKg");workload+=number(d,"crewDemand");
        if(cat=="crew"){seats+=number(d,"crewCapacity");manifest+=number(p,"crewCount",number(d,"crewCapacity"));if(!flag(p,"crewDisabled")&&!flag(p,"electronicsFailed"))available+=number(p,"crewAlive",number(p,"crewCount",number(d,"crewCapacity")));}probe=probe||(enabled&&text(d,"controllerKind")=="probe");
        const size_t nozzles=cat=="rcs"&&d.contains("nozzleAngles")?d["nozzleAngles"].size():0;
        // RCS valves have independent [0,1] levels in the real allocator. A
        // design envelope covers every installed nozzle; electrical control is
        // still one load per unit. This is a conservative hardware upper bound,
        // not a claim that every maneuver fires all (including opposing) mouths.
        double propulsion=number(d,"propulsionHeatW")*(cat=="rcs"?double(nozzles):1.);
        double power=actual?number(p,"lastElectricalW"):enabled?number(d,d.contains("ntrVariant")||d.contains("fusionVariant")?"controlPowerW":"powerW"):0,heat=actual?number(p,"lastWasteHeatW"):power*number(d,"electricalHeatFraction",1)+number(d,"metabolicHeatW")+(enabled?propulsion-number(d,"electricalExhaustPowerW")*nozzles:0);
        if(d.contains("laserVariant")){
            // Resource integration records idle/IR heat, while the continuous
            // weapon step records actual source/servo heat and power. Combine
            // the two once; a blueprint envelope excludes escaping light.
            if(actual){power+=number(p,"lastLaserPowerW");heat+=number(p,"lastWeaponWasteHeatW",number(p,"lastLaserWasteHeatW"));}
            else if(enabled){power+=number(d,"idlePowerW");heat=power-number(d,"laserOpticalPowerW");}
        }
        if(d.contains("gunId")){
            if(actual){power+=number(p,"lastGunPowerW");heat+=number(p,"lastWeaponWasteHeatW");}
            else if(enabled)for(const auto& gun:c.weapons.at("guns"))if(text(gun,"id")==text(d,"gunId")){
                const bool ciws=is_ciws_weapon_spec(gun);const auto ammunition=ciws?ciws_ammunition(gun,p):CiwsAmmunition{};
                const double kinetic=.5*(ciws?ammunition.mass_kg:number(gun,"massKg"))*std::pow(ciws?ammunition.speed_ms:number(gun,"speedMS"),2),rate=number(gun,"rateHz",1);
                heat=number(d,"idlePowerW")+(number(gun,"shotEnergyJ")>0?std::max(0.,power-kinetic*rate):power+kinetic*rate*number(gun,"chemicalHeatFraction",.1));break;
            }
        }
        if(!actual){if(text(d,"generatorKind")=="rtg")heat+=number(d,"sourceThermalW")-(enabled?number(d,"ratedGenerationW"):0);else if(enabled&&text(d,"generatorKind")=="fission")heat+=number(d,"ratedGenerationW")*(1/std::max(.001,number(d,"conversionEfficiency",.25))-1);}
        auto circuit=text(d,"thermalCircuit","external");double absorbed=actual?number(p,"thermalSolarW"):0,bound=cat=="thermal"?std::max(0.,number(d,"absorptivity"))*1361*number(d,"panelAreaM2")*number(d,"deployment",1):0;
        const auto environmental_circuit=circuit=="low"||circuit=="high"?circuit:"external";solar[environmental_circuit]=number(solar,environmental_circuit)+absorbed;solar_bound[environmental_circuit]=number(solar_bound,environmental_circuit)+bound;
        rows.push_back({{"id",text(p,"id")},{"name",text(d,"name")},{"powerW",power},{"heatW",std::max(0.,heat)},{"circuit",circuit},{"crew",number(d,"crewDemand")},{"rcsNozzleCount",nozzles},{"solarAbsorbedW",absorbed},{"solarAbsorbedMaxW",bound}});
        totals["power"]=number(totals,"power")+power;if(circuit=="low"||circuit=="high")totals[circuit]=number(totals,circuit)+std::max(0.,heat);
        if(enabled)capacity["power"]=number(capacity,"power")+number(d,"peakPowerW")*number(d,"deployment",1)+number(d,"ratedGenerationW")*number(p,"generatorLevel",1);
        if(cat=="thermal"&&(circuit=="low"||circuit=="high")){double health=std::clamp(number(p,"health",number(d,"hp"))/std::max(1.,number(d,"hp")),0.,1.),deployment=number(d,"deployment",1);bool pump=enabled&&(!actual||number(p,"lastElectricalW")>=number(d,"idlePowerW")*.5);if(pump)capacity[circuit]=number(capacity,circuit)+number(d,"ratedCoolingW")*deployment*health;
            // Stopping a pump stops transport, not thermal radiation. The four
            // panel cells may be at very different temperatures after firing.
            cooling[circuit]=number(cooling,circuit)+panel_radiated_power_w(p,d);
        }
    }
    bool autonomous=manifest==0&&probe;double structural=rows.empty()?0:.5+dry/40000;workload=autonomous?0:workload+structural;capacity["crew"]=available;totals["crew"]=workload;if(generation>=0&&(!requested_actual||actual))capacity["power"]=generation;if(autonomous)for(auto& row:rows)row["crew"]=0;
    return {{"rows",rows},{"capacity",capacity},{"totals",totals},{"actualCooling",cooling},{"actual",actual},{"requestedActual",requested_actual},{"telemetryReady",telemetry_ready},{"basis",{{"rcsHeat",actual?"recorded":"independent-installed-nozzle-upper-bound"},{"radiatorReferenceK",{{"low",300.},{"high",600.}}}}},{"environment",{{"solarAbsorbedW",solar},{"solarAbsorbedMaxW",solar_bound},{"solarIncludedInTotals",actual},{"solarBoundBasis","normal-incidence-unshadowed-1361Wm2"}}},{"staffing",{{"available",available},{"capacity",seats},{"structuralDemand",autonomous?0:structural},{"workload",workload},{"required",workload>0?std::max(1.,std::ceil(workload-1e-9)):0},{"autonomous",autonomous}}}};
}
Json exhaust_outlet(const Catalog& c,const Json& p,int index){
    const auto& d=c.definition(p);double w=number(d,"width"),h=number(d,"height"),reflection=flag(p,"mirrored")?-1:1;Vec2d local;double direction=PI,radius=h*.46;
    if(index<0){local={-w/2,0};if(d.contains("fusionVariant"))radius=fusion_outlet_radius(d);else if(is_ntr_definition(d))radius=ntr_outlet_radius(d);else if(is_chemical_engine_definition(d)){const auto outlets=chemical_engine_outlets(d);if(!outlets.empty()){local=outlets.front().center;radius=outlets.front().radius;}}}else{
        if(!d.contains("nozzleAngles")||index>=int(d["nozzleAngles"].size())||index<0)throw std::invalid_argument("Invalid exhaust nozzle");direction=d["nozzleAngles"][size_t(index)].get<double>()+PI;radius=std::min(w,h)*.155;local={std::cos(direction)*w/2,std::sin(direction)*h/2};
        if(is_rcs_definition(d)){const auto& ports=rcs_geometry(d).nozzles;if(size_t(index)>=ports.size())throw std::invalid_argument("Invalid authored RCS nozzle");const auto& port=ports[size_t(index)];local=port.outlet;radius=port.outlet_radius;direction=port.force_angle+PI;}
        else if(text(d,"category")=="rcs"){local=Vec2d{std::cos(direction),std::sin(direction)}*(std::min(w,h)*.48);radius=std::min(w,h)*.15;}
    }
    local.y*=reflection;auto offset=rotate(local,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};return {{"x",offset.x},{"y",offset.y},{"angle",wrap_angle(number(p,"angle")+direction*reflection)},{"radius",radius}};
}
Json main_engine_exhaust_outlets(const Catalog& c,const Json& p){
    const auto& d=c.definition(p);Json result=Json::array();
    if(!is_chemical_engine_definition(d)){auto outlet=exhaust_outlet(c,p);outlet["fraction"]=1.;result.push_back(std::move(outlet));return result;}
    const double reflection=flag(p,"mirrored")?-1.:1.,angle=number(p,"angle");const Vec2d origin{number(p,"x"),number(p,"y")};
    for(const auto& port:chemical_engine_outlets(d)){auto local=port.center;local.y*=reflection;auto point=rotate(local,angle)+origin;result.push_back({{"x",point.x},{"y",point.y},{"angle",wrap_angle(angle+PI*reflection)},{"radius",port.radius},{"fraction",port.thrust_fraction}});}
    return result;
}
Json exhaust_appearance(const std::string& fuel,double throttle,double pressure,double radius,bool main){
    struct Profile{const char* core;const char* middle;const char* edge;double opacity,exposure,spread;};
    static const std::map<std::string,Profile> profiles={{"d-he3",{"#fff7ff","#a6d7ff","#7662d6",.32,4.,1.05}},{"lox-rp1",{"#fff2c6","#ffc071","#f47c3a",.8,1.25,1.05}},{"lox-methane",{"#e5efff","#a8b5ef","#858adb",.43,2.05,1}},{"lox-hydrogen",{"#dde9ff","#bed5ee","#9ab2d4",.13,5.6,1.15}},{"ntr-hydrogen",{"#e3edfa","#bbcbdc","#90a8bc",.095,6.8,1.2}},{"ntr-methane",{"#edf0ff","#b9b2ef","#9686d2",.25,2.5,1.16}},{"ntr-water",{"#e4e8eb","#b4bec7","#8396a5",.035,4.0,1.05}},{"ntr-nitrogen",{"#e0e7f0","#acb9cb","#7c90a5",.018,4.4,1.10}},{"ntr-decane",{"#e4e4e9","#bab9c5","#8a91a1",.075,3.0,1.08}}};
    // This is a restrained qualitative visible-light palette, not a measured
    // exhaust spectrum or a brown atmospheric NO2 leak/cloud simulation.
    static const Profile hypergolic={"#fff0d8","#d6bb9d","#a59685",.20,2.2,1.12};
    const std::string family=(fuel=="lox-rp1-f1"||fuel=="lox-rp1-merlin-1d"||fuel=="lox-rp1-rd180")?"lox-rp1":(fuel=="lox-hydrogen-hm7b"||fuel=="lox-hydrogen-rl10b2")?"lox-hydrogen":fuel=="rcs-electrothermal-hydrogen"?"ntr-hydrogen":fuel;
    static const Profile hydrazine={"#edf0ef","#cbd3d6","#8d9ca5",.045,2.0,1.05},green={"#e9f0ef","#c0cdda","#9b9fba",.055,2.2,1.0},xenon={"#cbeaff","#8da9f5","#6151d1",.075,3.0,1.25},cold={"#d9e6eb","#b6cbd7","#91aebd",.004,1.0,1.35};
    auto found=profiles.find(family);const auto& p=family=="rcs-hydrazine"?hydrazine:family=="rcs-af-m315e"?green:family=="rcs-xenon"?xenon:family=="rcs-cold-nitrogen"?cold:family=="mmh-nto"?hypergolic:found==profiles.end()?profiles.at("lox-methane"):found->second;double level=std::clamp(throttle,0.,1.),expansion=18000*level/(18000*level+std::max(0.,pressure)+1);radius=std::max(.001,radius);
    return {{"core",p.core},{"middle",p.middle},{"edge",p.edge},{"length",radius*22*std::sqrt(level)*(main?1:.5)},{"halfAngle",(.06+.43*expansion)*p.spread},{"opacity",p.opacity*std::pow(level,.65)},{"displayOpacity",std::min(.98,p.opacity*p.exposure)*std::pow(level,.45)},{"radius",radius},{"diamonds",pressure>500&&level>.2}};
}
}
